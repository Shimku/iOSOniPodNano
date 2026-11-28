/* ARM32 iOS 7.1.2 mach_vm_* (4800..4819) 64-bit wire adapters for N31 XNU.
 * On iOS 7.1.2 armv7 userland, mach_vm_address_t and mach_vm_size_t are 64-bit
 * on the MIG wire, whereas XNU 2050 ARM32 mach_vm_server.c expects 32-bit.
 */
#ifndef IOS7N31_MACH_VM_WIRE_H
#define IOS7N31_MACH_VM_WIRE_H

static inline uint32_t n31_vmw_get(const unsigned char *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline void n31_vmw_put(unsigned char *p, uint32_t v)
{
    memcpy(p, &v, sizeof(v));
}

/* Returns non-zero tag (msgh_id) if request was narrowed from 64-bit wire to 32-bit.
 * Sets *extra_reply_bytes to additional bytes needed in the reply buffer. */
static int n31_mach_vm_request32(unsigned char *msg, size_t len, uint32_t *extra_reply_bytes)
{
    uint32_t id, bits;
    *extra_reply_bytes = 0;
    if (len < 36 || n31_vmw_get(msg + 4) != len)
        return 0;
    bits = n31_vmw_get(msg);
    id = n31_vmw_get(msg + 20);
    if (id < 4800 || id > 4819)
        return 0;

    if (!(bits & 0x80000000U)) {
        /* Simple requests: Head(24) + NDR(8) at offset 24..31 */
        if (msg[28] != 1)
            return 0;

        switch (id) {
        case 4800: /* mach_vm_allocate: addr64(32), size64(40), flags32(48) -> 52B => 44B */
            if (len != 52 || n31_vmw_get(msg + 36) || n31_vmw_get(msg + 44))
                return 0;
            n31_vmw_put(msg + 36, n31_vmw_get(msg + 40)); /* size */
            n31_vmw_put(msg + 40, n31_vmw_get(msg + 48)); /* flags */
            memset(msg + 44, 0, 8);
            n31_vmw_put(msg + 4, 44);
            *extra_reply_bytes = 4;
            return 4800;

        case 4801: /* mach_vm_deallocate: addr64(32), size64(40) -> 48B => 40B */
        case 4804: /* mach_vm_read: addr64(32), size64(40) -> 48B => 40B */
            if (len != 48 || n31_vmw_get(msg + 36) || n31_vmw_get(msg + 44))
                return 0;
            n31_vmw_put(msg + 36, n31_vmw_get(msg + 40)); /* size */
            memset(msg + 40, 0, 8);
            n31_vmw_put(msg + 4, 40);
            return (int)id;

        case 4802: /* mach_vm_protect: addr64(32), size64(40), set_max(48), prot(52) -> 56B => 48B */
            if (len != 56 || n31_vmw_get(msg + 36) || n31_vmw_get(msg + 44))
                return 0;
            n31_vmw_put(msg + 36, n31_vmw_get(msg + 40)); /* size */
            n31_vmw_put(msg + 40, n31_vmw_get(msg + 48)); /* set_maximum */
            n31_vmw_put(msg + 44, n31_vmw_get(msg + 52)); /* new_protection */
            memset(msg + 48, 0, 8);
            n31_vmw_put(msg + 4, 48);
            return 4802;

        case 4803: /* mach_vm_inherit: addr64(32), size64(40), inherit(48) -> 52B => 44B */
        case 4809: /* mach_vm_msync: addr64(32), size64(40), flags(48) -> 52B => 44B */
        case 4810: /* mach_vm_behavior_set: addr64(32), size64(40), behav(48) -> 52B => 44B */
            if (len != 52 || n31_vmw_get(msg + 36) || n31_vmw_get(msg + 44))
                return 0;
            n31_vmw_put(msg + 36, n31_vmw_get(msg + 40)); /* size */
            n31_vmw_put(msg + 40, n31_vmw_get(msg + 48)); /* arg3 */
            memset(msg + 44, 0, 8);
            n31_vmw_put(msg + 4, 44);
            return (int)id;

        case 4807: /* mach_vm_copy: src64(32), size64(40), dst64(48) -> 56B => 44B */
        case 4808: /* mach_vm_read_overwrite: addr64(32), size64(40), data64(48) -> 56B => 44B */
            if (len != 56 || n31_vmw_get(msg + 36) || n31_vmw_get(msg + 44) || n31_vmw_get(msg + 52))
                return 0;
            n31_vmw_put(msg + 36, n31_vmw_get(msg + 40)); /* size */
            n31_vmw_put(msg + 40, n31_vmw_get(msg + 48)); /* dst/data */
            memset(msg + 44, 0, 12);
            n31_vmw_put(msg + 4, 44);
            if (id == 4808)
                *extra_reply_bytes = 4;
            return (int)id;

        case 4812: /* mach_vm_machine_attribute: addr64(32), size64(40), attr(48), val(52) -> 56B => 48B */
            if (len != 56 || n31_vmw_get(msg + 36) || n31_vmw_get(msg + 44))
                return 0;
            n31_vmw_put(msg + 36, n31_vmw_get(msg + 40));
            n31_vmw_put(msg + 40, n31_vmw_get(msg + 48));
            n31_vmw_put(msg + 44, n31_vmw_get(msg + 52));
            memset(msg + 48, 0, 8);
            n31_vmw_put(msg + 4, 48);
            return 4812;

        case 4814: /* mach_vm_page_query: offset64(32) -> 40B => 36B */
            if (len != 40 || n31_vmw_get(msg + 36))
                return 0;
            memset(msg + 36, 0, 4);
            n31_vmw_put(msg + 4, 36);
            return 4814;

        case 4815: /* mach_vm_region_recurse: addr64(32), depth(40), infoCnt(44) -> 48B => 44B */
        case 4816: /* mach_vm_region: addr64(32), flavor(40), infoCnt(44) -> 48B => 44B */
        case 4818: /* mach_vm_purgable_control: addr64(32), control(40), state(44) -> 48B => 44B */
        case 4819: /* mach_vm_page_info: addr64(32), flavor(40), infoCnt(44) -> 48B => 44B */
            if (len != 48 || n31_vmw_get(msg + 36))
                return 0;
            n31_vmw_put(msg + 36, n31_vmw_get(msg + 40));
            n31_vmw_put(msg + 40, n31_vmw_get(msg + 44));
            memset(msg + 44, 0, 4);
            n31_vmw_put(msg + 4, 44);
            if (id == 4815 || id == 4816)
                *extra_reply_bytes = 8;
            return (int)id;

        default:
            return 0;
        }
    } else {
        /* Complex requests: Head(24) + body(4) + 1 kernel descriptor(16) + NDR(8) = offset 52 */
        if (id == 4806 && len == 64 && n31_vmw_get(msg + 24) == 1 && msg[48] == 1) {
            /* mach_vm_write: addr64(52..59), dataCnt(60..63) -> 60B */
            if (n31_vmw_get(msg + 56))
                return 0;
            n31_vmw_put(msg + 56, n31_vmw_get(msg + 60)); /* dataCnt */
            memset(msg + 60, 0, 4);
            n31_vmw_put(msg + 4, 60);
            return 4806;
        }
        if (id == 4811 && len == 104 && n31_vmw_get(msg + 24) == 1 && msg[48] == 1) {
            /* mach_vm_map with MACH_PORT_NULL object (not matched by ios7lab_named_map_request32) */
            uint32_t tail[10];
            if (n31_vmw_get(msg + 56) || n31_vmw_get(msg + 64) || n31_vmw_get(msg + 72))
                return 0;
            tail[0] = n31_vmw_get(msg + 52); /* address */
            tail[1] = n31_vmw_get(msg + 60); /* size */
            tail[2] = n31_vmw_get(msg + 68); /* mask */
            tail[3] = n31_vmw_get(msg + 76); /* flags */
            tail[4] = n31_vmw_get(msg + 80); /* offset lo */
            tail[5] = n31_vmw_get(msg + 84); /* offset hi */
            tail[6] = n31_vmw_get(msg + 88); /* copy */
            tail[7] = n31_vmw_get(msg + 92); /* cur_prot */
            tail[8] = n31_vmw_get(msg + 96); /* max_prot */
            tail[9] = n31_vmw_get(msg + 100); /* inheritance */
            memcpy(msg + 52, tail, sizeof(tail));
            memset(msg + 92, 0, 12);
            n31_vmw_put(msg + 4, 92);
            *extra_reply_bytes = 4;
            return 4811;
        }
    }
    return 0;
}

static void n31_mach_vm_reply64(int tag, unsigned char *reply, size_t capacity)
{
    uint32_t bits = n31_vmw_get(reply);
    uint32_t sz = n31_vmw_get(reply + 4);
    uint32_t rid = n31_vmw_get(reply + 20);

    switch (tag) {
    case 4800: /* mach_vm_allocate reply 4900: RetCode(32), addr32(36) => 40B -> 44B */
    case 4808: /* mach_vm_read_overwrite reply 4908: RetCode(32), outsize32(36) => 40B -> 44B */
    case 4811: /* mach_vm_map reply 4911: RetCode(32), addr32(36) => 40B -> 44B */
        if (!(bits & 0x80000000U) && rid == (uint32_t)(tag + 100) &&
            sz == 40 && capacity >= 44 && n31_vmw_get(reply + 32) == 0) {
            n31_vmw_put(reply + 40, 0);
            n31_vmw_put(reply + 4, 44);
        }
        break;

    case 4815: /* mach_vm_region_recurse reply 4915: Head(24)+NDR(8)+Ret(4)+addr(4)+size(4)+depth(4)+infoCnt(4)+info[N] */
        if (!(bits & 0x80000000U) && rid == 4915 &&
            sz >= 52 && sz + 8 <= capacity && n31_vmw_get(reply + 32) == 0) {
            uint32_t addr = n31_vmw_get(reply + 36);
            uint32_t rsize = n31_vmw_get(reply + 40);
            size_t tail_len = sz - 44; /* depth + infoCnt + info[] */
            memmove(reply + 52, reply + 44, tail_len);
            n31_vmw_put(reply + 36, addr);
            n31_vmw_put(reply + 40, 0);
            n31_vmw_put(reply + 44, rsize);
            n31_vmw_put(reply + 48, 0);
            n31_vmw_put(reply + 4, sz + 8);
        }
        break;

    case 4816: /* mach_vm_region reply 4916: complex Head(24)+body(4)+port(16)+NDR(8)+addr(4)+size(4)+infoCnt(4)+info[N] */
        if ((bits & 0x80000000U) && rid == 4916 &&
            sz >= 64 && sz + 8 <= capacity) {
            uint32_t addr = n31_vmw_get(reply + 52);
            uint32_t rsize = n31_vmw_get(reply + 56);
            size_t tail_len = sz - 60; /* infoCnt + info[] */
            memmove(reply + 68, reply + 60, tail_len);
            n31_vmw_put(reply + 52, addr);
            n31_vmw_put(reply + 56, 0);
            n31_vmw_put(reply + 60, rsize);
            n31_vmw_put(reply + 64, 0);
            n31_vmw_put(reply + 4, sz + 8);
        }
        break;

    default:
        break;
    }
}

#endif /* IOS7N31_MACH_VM_WIRE_H */
