/* nano_scsi — single-session bulk C6/98 read/write/exec for iPod Nano 7 on macOS.
 * Based on ipod_sg_raw.c (MIT License, Copyright (c) 2026 Raphmatt).
 *
 * Usage:
 *   nano_scsi <disk> read  <hex_addr> <len> <outfile>
 *   nano_scsi <disk> write <hex_addr> <infile>
 *   nano_scsi <disk> exec  <hex_addr> [timeout_ms]
 *
 * The caller must unmount the iPod volume (diskutil unmountDisk <disk>) before invoking.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/scsi/SCSITaskLib.h>
#include <mach/mach_vm.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static uint64_t usb_parent(io_registry_entry_t entry) {
    io_registry_entry_t cur = entry, parent = 0;
    IOObjectRetain(cur);
    while (cur) {
        if (IOObjectConformsTo(cur, "IOUSBHostDevice") ||
            IOObjectConformsTo(cur, "IOUSBDevice")) {
            uint64_t id = 0;
            IORegistryEntryGetRegistryEntryID(cur, &id);
            IOObjectRelease(cur);
            return id;
        }
        IOReturn rc = IORegistryEntryGetParentEntry(cur, kIOServicePlane, &parent);
        IOObjectRelease(cur);
        if (rc) break;
        cur = parent;
    }
    return 0;
}

static int scsi_c6_98(SCSITaskDeviceInterface **dev, uint8_t sub, uint32_t addr,
                      void *buf, uint32_t len, uint8_t dir, UInt32 timeout_ms) {
    SCSITaskInterface **task = (*dev)->CreateSCSITask(dev);
    if (!task) {
        fprintf(stderr, "nano_scsi: CreateSCSITask failed\n");
        return -1;
    }
    UInt8 cdb[10] = {
        0xc6, 0x98, sub,
        (uint8_t)(addr >> 24),
        (uint8_t)(addr >> 16),
        (uint8_t)(addr >> 8),
        (uint8_t)(addr),
        0, 0, 0
    };
    IOReturn kr = (*task)->SetCommandDescriptorBlock(task, cdb, 10);
    if (kr) {
        fprintf(stderr, "nano_scsi: SetCommandDescriptorBlock 0x%08x\n", kr);
        (*task)->Release(task);
        return -1;
    }
    SCSITaskSGElement sg = { (mach_vm_address_t)buf, (mach_vm_size_t)len };
    kr = (*task)->SetScatterGatherEntries(task, len ? &sg : NULL, len ? 1 : 0, (UInt64)len, dir);
    if (kr) {
        fprintf(stderr, "nano_scsi: SetScatterGatherEntries 0x%08x\n", kr);
        (*task)->Release(task);
        return -1;
    }
    (*task)->SetTimeoutDuration(task, timeout_ms);
    SCSI_Sense_Data sense;
    memset(&sense, 0, sizeof(sense));
    SCSITaskStatus status = 0xff;
    UInt64 realized = 0;
    kr = (*task)->ExecuteTaskSync(task, &sense, &status, &realized);
    (*task)->Release(task);
    if (kr != kIOReturnSuccess || status != kSCSITaskStatus_GOOD || realized != (UInt64)len) {
        fprintf(stderr, "nano_scsi: sub=%02x addr=0x%08x kr=0x%08x status=0x%02x realized=%llu/%u\n",
                sub, addr, kr, status, realized, len);
        return -1;
    }
    return 0;
}

static int scsi_read10(SCSITaskDeviceInterface **dev, uint32_t lba, uint16_t nblks,
                       void *buf, uint32_t blk_sz, UInt32 timeout_ms) {
    SCSITaskInterface **task = (*dev)->CreateSCSITask(dev);
    if (!task) {
        fprintf(stderr, "nano_scsi: CreateSCSITask failed\n");
        return -1;
    }
    UInt8 cdb[10] = {
        0x28, 0,
        (uint8_t)(lba >> 24), (uint8_t)(lba >> 16),
        (uint8_t)(lba >> 8),  (uint8_t)(lba),
        0,
        (uint8_t)(nblks >> 8), (uint8_t)(nblks),
        0
    };
    uint32_t len = (uint32_t)nblks * blk_sz;
    IOReturn kr = (*task)->SetCommandDescriptorBlock(task, cdb, 10);
    if (kr) { (*task)->Release(task); return -1; }
    SCSITaskSGElement sg = { (mach_vm_address_t)buf, (mach_vm_size_t)len };
    kr = (*task)->SetScatterGatherEntries(task, &sg, 1, (UInt64)len, kSCSIDataTransfer_FromTargetToInitiator);
    if (kr) { (*task)->Release(task); return -1; }
    (*task)->SetTimeoutDuration(task, timeout_ms);
    SCSI_Sense_Data sense;
    memset(&sense, 0, sizeof(sense));
    SCSITaskStatus status = 0xff;
    UInt64 realized = 0;
    kr = (*task)->ExecuteTaskSync(task, &sense, &status, &realized);
    (*task)->Release(task);
    if (kr != kIOReturnSuccess || status != kSCSITaskStatus_GOOD || realized != (UInt64)len) {
        fprintf(stderr, "nano_scsi: read10 lba=0x%x n=%u kr=0x%08x status=0x%02x realized=%llu/%u\n",
                lba, nblks, kr, status, realized, len);
        return -1;
    }
    return 0;
}

static int scsi_start_unit(SCSITaskDeviceInterface **dev) {
    SCSITaskInterface **task = (*dev)->CreateSCSITask(dev);
    if (!task) return -1;
    UInt8 cdb[6] = { 0x1b, 0x00, 0x00, 0x00, 0x03, 0x00 };
    IOReturn kr = (*task)->SetCommandDescriptorBlock(task, cdb, 6);
    if (kr) { (*task)->Release(task); return -1; }
    (*task)->SetTimeoutDuration(task, 10000);
    SCSI_Sense_Data sense;
    memset(&sense, 0, sizeof(sense));
    SCSITaskStatus status = 0xff;
    UInt64 realized = 0;
    kr = (*task)->ExecuteTaskSync(task, &sense, &status, &realized);
    (*task)->Release(task);
    return (kr == kIOReturnSuccess && status == kSCSITaskStatus_GOOD) ? 0 : -1;
}

static int nub_has_bsd_media(io_service_t nub) {
    CFTypeRef prop = IORegistryEntrySearchCFProperty(
        nub, kIOServicePlane, CFSTR("BSD Name"),
        kCFAllocatorDefault, kIORegistryIterateRecursively);
    if (prop) {
        CFRelease(prop);
        return 1;
    }
    return 0;
}

static SCSITaskDeviceInterface **open_ipod(const char *disk, IOCFPlugInInterface ***plug_out) {
    int want_ejected = (strcmp(disk, "ejected") == 0);
    uint64_t usb = 0;
    if (!want_ejected) {
        const char *bsd = strrchr(disk, '/');
        bsd = bsd ? bsd + 1 : disk;

        io_service_t media = IOServiceGetMatchingService(
            kIOMainPortDefault, IOBSDNameMatching(kIOMainPortDefault, 0, bsd));
        usb = media ? usb_parent(media) : 0;
        if (media) IOObjectRelease(media);
        if (!usb) {
            fprintf(stderr, "nano_scsi: could not resolve USB parent for %s\n", disk);
            return NULL;
        }
    }

    io_iterator_t it = 0;
    IOReturn kr = IOServiceGetMatchingServices(
        kIOMainPortDefault, IOServiceMatching("com_apple_driver_iPodSBCNub"), &it);
    if (kr) {
        fprintf(stderr, "nano_scsi: IOServiceGetMatchingServices 0x%08x\n", kr);
        return NULL;
    }

    io_service_t candidate = 0, svc = 0;
    while ((candidate = IOIteratorNext(it))) {
        int match = want_ejected ? !nub_has_bsd_media(candidate) : (usb_parent(candidate) == usb);
        if (match) {
            if (svc) {
                IOObjectRelease(candidate);
                IOObjectRelease(svc);
                svc = 0;
                break;
            }
            svc = candidate;
        } else {
            IOObjectRelease(candidate);
        }
    }
    IOObjectRelease(it);
    if (!svc) {
        fprintf(stderr, "nano_scsi: no unique iPodSBCNub for %s\n", disk);
        return NULL;
    }

    IOCFPlugInInterface **plug = NULL;
    SInt32 score = 0;
    kr = IOCreatePlugInInterfaceForService(
        svc, kIOSCSITaskDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plug, &score);
    IOObjectRelease(svc);
    if (kr || !plug) {
        fprintf(stderr, "nano_scsi: IOCreatePlugInInterfaceForService 0x%08x\n", kr);
        return NULL;
    }

    SCSITaskDeviceInterface **dev = NULL;
    HRESULT hr = (*plug)->QueryInterface(
        plug, CFUUIDGetUUIDBytes(kIOSCSITaskDeviceInterfaceID), (LPVOID *)&dev);
    if (hr || !dev) {
        fprintf(stderr, "nano_scsi: QueryInterface 0x%08x\n", (unsigned)hr);
        IODestroyPlugInInterface(plug);
        return NULL;
    }

    kr = (*dev)->ObtainExclusiveAccess(dev);
    if (kr) {
        fprintf(stderr, "nano_scsi: ObtainExclusiveAccess 0x%08x (unmount first)\n", kr);
        (*dev)->Release(dev);
        IODestroyPlugInInterface(plug);
        return NULL;
    }
    *plug_out = plug;
    return dev;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage:\n"
                        "  %s <disk|ejected> read  <addr> <len> <outfile>\n"
                        "  %s <disk|ejected> write <addr> <infile>\n"
                        "  %s <disk|ejected> exec  <addr> [timeout_ms]\n"
                        "  %s <disk|ejected> reload\n",
                argv[0], argv[0], argv[0], argv[0]);
        return 1;
    }
    const char *disk = argv[1];
    const char *op = argv[2];
    uint32_t addr = (argc >= 4) ? (uint32_t)strtoul(argv[3], NULL, 0) : 0;

    IOCFPlugInInterface **plug = NULL;
    SCSITaskDeviceInterface **dev = open_ipod(disk, &plug);
    if (!dev) return 2;

    uint8_t *blk = valloc(512);
    if (!blk) {
        perror("valloc");
        (*dev)->ReleaseExclusiveAccess(dev);
        (*dev)->Release(dev);
        IODestroyPlugInInterface(plug);
        return 1;
    }

    int rc = 0;
    if (strcmp(op, "reload") == 0) {
        rc = (scsi_start_unit(dev) == 0) ? 0 : 3;
    } else if (strcmp(op, "read") == 0) {
        if (argc < 6) { fprintf(stderr, "read needs <addr> <len> <outfile>\n"); rc = 1; goto out; }
        uint32_t len = (uint32_t)strtoul(argv[4], NULL, 0);
        const char *outfile = argv[5];
        int fd = open(outfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) { perror(outfile); rc = 1; goto out; }
        uint32_t done = 0;
        while (done < len) {
            uint32_t cur = addr + done;
            uint32_t base = cur & ~511u;
            uint32_t off = cur - base;
            uint32_t take = 512u - off;
            if (take > len - done) take = len - done;
            if (scsi_c6_98(dev, 2, base, blk, 512, kSCSIDataTransfer_FromTargetToInitiator, 10000) != 0) {
                rc = 3;
                break;
            }
            if (write(fd, blk + off, take) != (ssize_t)take) {
                perror("write");
                rc = 1;
                break;
            }
            done += take;
        }
        close(fd);
    } else if (strcmp(op, "write") == 0) {
        if (argc < 5) { fprintf(stderr, "write needs <addr> <infile>\n"); rc = 1; goto out; }
        const char *infile = argv[4];
        struct stat st;
        if (stat(infile, &st) != 0) { perror(infile); rc = 1; goto out; }
        uint32_t len = (uint32_t)st.st_size;
        uint8_t *data = malloc(len ? len : 1);
        if (!data) { perror("malloc"); rc = 1; goto out; }
        int fd = open(infile, O_RDONLY);
        if (fd < 0) { perror(infile); free(data); rc = 1; goto out; }
        uint32_t rd = 0;
        while (rd < len) {
            ssize_t n = read(fd, data + rd, len - rd);
            if (n <= 0) { perror("read"); close(fd); free(data); rc = 1; goto out; }
            rd += (uint32_t)n;
        }
        close(fd);

        uint32_t done = 0;
        while (done < len) {
            uint32_t cur = addr + done;
            uint32_t base = cur & ~511u;
            uint32_t off = cur - base;
            uint32_t put = 512u - off;
            if (put > len - done) put = len - done;
            if (off != 0 || put != 512u) {
                if (scsi_c6_98(dev, 2, base, blk, 512, kSCSIDataTransfer_FromTargetToInitiator, 10000) != 0) {
                    rc = 3;
                    break;
                }
            }
            memcpy(blk + off, data + done, put);
            if (scsi_c6_98(dev, 1, base, blk, 512, kSCSIDataTransfer_FromInitiatorToTarget, 10000) != 0) {
                rc = 3;
                break;
            }
            done += put;
        }
        free(data);
    } else if (strcmp(op, "readlba") == 0) {
        if (argc < 6) { fprintf(stderr, "readlba needs <lba> <nblks> <outfile> [blk_sz]\n"); rc = 1; goto out; }
        uint32_t lba = addr;
        uint32_t nblks = (uint32_t)strtoul(argv[4], NULL, 0);
        const char *outfile = argv[5];
        uint32_t blk_sz = (argc >= 7) ? (uint32_t)strtoul(argv[6], NULL, 0) : 4096u;
        int fd = open(outfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) { perror(outfile); rc = 1; goto out; }
        uint32_t max_chunk = 32u;
        uint8_t *lbuf = valloc(max_chunk * blk_sz);
        if (!lbuf) { perror("valloc"); close(fd); rc = 1; goto out; }
        uint32_t done = 0;
        while (done < nblks) {
            uint16_t chunk = (uint16_t)((nblks - done > max_chunk) ? max_chunk : (nblks - done));
            if (scsi_read10(dev, lba + done, chunk, lbuf, blk_sz, 10000) != 0) {
                rc = 3;
                break;
            }
            uint32_t bytes = (uint32_t)chunk * blk_sz;
            if (write(fd, lbuf, bytes) != (ssize_t)bytes) {
                perror("write");
                rc = 1;
                break;
            }
            done += chunk;
        }
        free(lbuf);
        close(fd);
    } else if (strcmp(op, "exec") == 0) {
        UInt32 timeout_ms = argc >= 5 ? (UInt32)strtoul(argv[4], NULL, 0) : 10000;
        if (scsi_c6_98(dev, 3, addr, NULL, 0, kSCSIDataTransfer_NoDataTransfer, timeout_ms) != 0) {
            rc = 3;
        }
    } else {
        fprintf(stderr, "unknown op: %s\n", op);
        rc = 1;
    }

out:
    free(blk);
    (*dev)->ReleaseExclusiveAccess(dev);
    (*dev)->Release(dev);
    IODestroyPlugInInterface(plug);
    return rc;
}
