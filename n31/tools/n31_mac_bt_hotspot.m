/*
 * n31_mac_bt_hotspot.m -- macOS Bluetooth PAN-NAP Personal Hotspot Bridge for iPod nano 7G (N31).
 *
 * Publishes a standard Bluetooth PAN-NAP (UUID 0x1116, L2CAP PSM 0x000F BNEP) SDP service
 * via IOBluetooth on macOS (since macOS 12+ removed built-in Bluetooth PAN sharing), accepts
 * incoming BNEP connections from iOS 4.2.1 BTServer (or any PAN-U client), and bridges raw
 * Ethernet frames over UDP 127.0.0.1:4556 to n31_pan_router.py (zero-root DHCP + DNS + TCP NAT).
 *
 * Build:
 *   clang -O2 -fobjc-arc -framework Foundation -framework IOBluetooth \
 *         n31/tools/n31_mac_bt_hotspot.m -o build/n31_mac_bt_hotspot
 *
 * Usage:
 *   1. Run: python3 n31/tools/n31_pan_router.py
 *   2. Run: ./build/n31_mac_bt_hotspot   (click "Allow Bluetooth" on first launch if prompted)
 *   3. On iPod nano 7G: Settings -> General -> Bluetooth -> tap your Mac -> Personal Hotspot active!
 */
#import <Foundation/Foundation.h>
#import <IOBluetooth/IOBluetooth.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>

@interface N31PanNapBridge : NSObject <IOBluetoothL2CAPChannelDelegate> {
    uint8_t _localMac[6];
    uint8_t _remoteMac[6];
}
@property (nonatomic, strong) IOBluetoothL2CAPChannel *bnepChannel;
@property (nonatomic, strong) IOBluetoothUserNotification *l2capNotif;
@property (nonatomic, assign) BluetoothSDPServiceRecordHandle sdpHandle;
@property (nonatomic, assign) int udpFd;
@property (nonatomic, strong) dispatch_source_t udpReadSrc;
- (BOOL)start;
@end

@implementation N31PanNapBridge

- (void)sendL2CAP:(const uint8_t *)bytes length:(size_t)len {
    if (!self.bnepChannel || !bytes || len == 0) return;
    [self.bnepChannel writeAsync:(void *)bytes length:(UInt16)len refcon:NULL];
}

static NSDictionary *sdpUuid16(uint16_t v) {
    uint16_t be = OSSwapHostToBigInt16(v);
    return @{ @"DataElementType": @3, @"DataElementSize": @2,
              @"DataElementValue": [NSData dataWithBytes:&be length:2] };
}
static NSDictionary *sdpUint16(uint16_t v) {
    return @{ @"DataElementType": @1, @"DataElementSize": @2, @"DataElementValue": @((int)v) };
}
static NSDictionary *sdpUint32(uint32_t v) {
    return @{ @"DataElementType": @1, @"DataElementSize": @4, @"DataElementValue": @((unsigned int)v) };
}

- (BOOL)start {
    IOBluetoothHostController *hc = [IOBluetoothHostController defaultController];
    NSString *addrStr = [hc addressAsString];
    NSLog(@"[N31-PAN-MAC] Local Bluetooth controller: %@ (%@)",
          [hc nameAsString] ?: @"Mac", addrStr ?: @"unknown");
    if (addrStr) {
        unsigned m[6] = {0};
        if (sscanf(addrStr.UTF8String, "%x-%x-%x-%x-%x-%x",
                   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6 ||
            sscanf(addrStr.UTF8String, "%x:%x:%x:%x:%x:%x",
                   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
            for (int i = 0; i < 6; i++) _localMac[i] = (uint8_t)m[i];
        }
    }

    /* Bind non-blocking UDP socket to bridge frames <-> n31_pan_router.py (127.0.0.1:4556) */
    self.udpFd = socket(AF_INET, SOCK_DGRAM, 0);
    if (self.udpFd < 0) {
        NSLog(@"[N31-PAN-MAC] Failed to create UDP socket");
        return NO;
    }
    fcntl(self.udpFd, F_SETFL, fcntl(self.udpFd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(0);
    bind(self.udpFd, (struct sockaddr *)&sa, sizeof(sa));

    __weak typeof(self) weakSelf = self;
    self.udpReadSrc = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, self.udpFd, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(self.udpReadSrc, ^{
        typeof(self) s = weakSelf;
        if (!s || !s.bnepChannel) return;
        uint8_t buf[1600];
        for (int burst = 0; burst < 8; burst++) {
            ssize_t r = recv(s.udpFd, buf + 1, sizeof(buf) - 1, 0);
            if (r < 14) break;
            buf[0] = 0x00; /* BNEP_GENERAL_ETHERNET */
            [s sendL2CAP:buf length:(size_t)(r + 1)];
        }
    });
    dispatch_resume(self.udpReadSrc);

    /* Publish standard PAN-NAP (UUID 0x1116, L2CAP PSM 0x000F BNEP) SDP record */
    NSDictionary *sdpDict = @{
        @"0001 - ServiceClassIDList": @[ sdpUuid16(0x1116) ],
        @"0004 - ProtocolDescriptorList": @[
            @[ sdpUuid16(0x0100), sdpUint16(0x000f) ],
            @[ sdpUuid16(0x000f), sdpUint16(0x0100), @[ sdpUint16(0x0800), sdpUint16(0x0806), sdpUint16(0x86dd) ] ],
        ],
        @"0005 - BrowseGroupList": @[ sdpUuid16(0x1002) ],
        @"0009 - BluetoothProfileDescriptorList": @[
            @[ sdpUuid16(0x1116), sdpUint16(0x0100) ],
        ],
        @"0100 - ServiceName*": @"Network Access Point",
        @"0101 - ServiceDescription*": @"N31 Personal Hotspot",
        @"030a - SecurityDescription": sdpUint16(0x0001),
        @"030b - NetAccessType": sdpUint16(0x0005),
        @"030c - MaxNetAccessRate": sdpUint32(0x001312d0),
    };
    IOBluetoothSDPServiceRecord *rec = [IOBluetoothSDPServiceRecord publishedServiceRecordWithDictionary:sdpDict];
    if (!rec) {
        NSLog(@"[N31-PAN-MAC] ERROR: Failed to publish PAN-NAP SDP record (check Bluetooth privacy permission!)");
        return NO;
    }
    BluetoothSDPServiceRecordHandle h = 0;
    [rec getServiceRecordHandle:&h];
    self.sdpHandle = h;
    NSLog(@"[N31-PAN-MAC] Published PAN-NAP (0x1116) SDP record handle=0x%08x", (unsigned)h);

    /* Listen for incoming L2CAP PSM 0x000F (BNEP) connections */
    self.l2capNotif = [IOBluetoothL2CAPChannel registerForChannelOpenNotifications:self
                                                                         selector:@selector(l2capOpened:channel:)
                                                                          withPSM:0x000f
                                                                        direction:kIOBluetoothUserNotificationChannelDirectionIncoming];
    if (!self.l2capNotif) {
        NSLog(@"[N31-PAN-MAC] ERROR: Failed to register L2CAP PSM 0x000F listener");
        return NO;
    }
    NSLog(@"[N31-PAN-MAC] Listening for iPod nano 7G BNEP (PSM 0x000F) -> UDP 127.0.0.1:4556...");
    return YES;
}

- (void)l2capOpened:(IOBluetoothUserNotification *)notif channel:(IOBluetoothL2CAPChannel *)channel {
    (void)notif;
    IOBluetoothDevice *dev = channel.device;
    NSLog(@"[N31-PAN-MAC] BNEP L2CAP channel OPEN from %@ (%@) MTU=%u",
          dev.name ?: @"device", dev.addressString ?: @"?", channel.outgoingMTU);
    if (dev.addressString) {
        unsigned m[6] = {0};
        if (sscanf(dev.addressString.UTF8String, "%x-%x-%x-%x-%x-%x",
                   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6 ||
            sscanf(dev.addressString.UTF8String, "%x:%x:%x:%x:%x:%x",
                   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
            for (int i = 0; i < 6; i++) _remoteMac[i] = (uint8_t)m[i];
        }
    }
    self.bnepChannel = channel;
    [channel setDelegate:self];
}

- (void)l2capChannelData:(IOBluetoothL2CAPChannel *)channel data:(void *)dataPointer length:(size_t)n {
    (void)channel;
    const uint8_t *m = (const uint8_t *)dataPointer;
    if (!m || n < 1) return;
    uint8_t btype = m[0] & 0x7f;
    BOOL ext = (m[0] & 0x80) != 0;
    size_t off = 1;

    if (btype == 0x01) { /* BNEP_CONTROL */
        if (n >= 2) {
            uint8_t ctl = m[1];
            if (ctl == 0x01) {
                uint8_t rsp[4] = { 0x01, 0x02, 0x00, 0x00 };
                [self sendL2CAP:rsp length:sizeof(rsp)];
                NSLog(@"[N31-PAN-MAC] BNEP Setup Connection ACCEPTED!");
            } else if (ctl == 0x03) {
                uint8_t rsp[4] = { 0x01, 0x04, 0x00, 0x00 };
                [self sendL2CAP:rsp length:sizeof(rsp)];
            } else if (ctl == 0x05) {
                uint8_t rsp[4] = { 0x01, 0x06, 0x00, 0x00 };
                [self sendL2CAP:rsp length:sizeof(rsp)];
            }
        }
        return;
    }

    uint8_t eth[1600];
    switch (btype) {
    case 0x00:
        if (n < off + 14) return;
        memcpy(eth, m + off, 14);
        off += 14;
        break;
    case 0x02:
        if (n < off + 2) return;
        memcpy(eth, _localMac, 6);
        memcpy(eth + 6, _remoteMac, 6);
        memcpy(eth + 12, m + off, 2);
        off += 2;
        break;
    case 0x03:
        if (n < off + 8) return;
        memcpy(eth, _localMac, 6);
        memcpy(eth + 6, m + off, 6);
        memcpy(eth + 12, m + off + 6, 2);
        off += 8;
        break;
    case 0x04:
        if (n < off + 8) return;
        memcpy(eth, m + off, 6);
        memcpy(eth + 6, _remoteMac, 6);
        memcpy(eth + 12, m + off + 6, 2);
        off += 8;
        break;
    default:
        return;
    }
    while (ext && off + 2 <= n) {
        uint8_t et = m[off], el = m[off + 1];
        ext = (et & 0x80) != 0;
        off += 2 + el;
    }
    if (off > n) return;
    size_t ethLen = 14 + (n - off);
    if (ethLen > sizeof(eth)) return;
    memcpy(eth + 14, m + off, n - off);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    dst.sin_port = htons(4556);
    sendto(self.udpFd, eth, ethLen, 0, (struct sockaddr *)&dst, sizeof(dst));
}

- (void)l2capChannelClosed:(IOBluetoothL2CAPChannel *)channel {
    (void)channel;
    NSLog(@"[N31-PAN-MAC] BNEP L2CAP channel closed");
    self.bnepChannel = nil;
}

@end

int main(int argc, const char *argv[]) {
    (void)argc; (void)argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    fprintf(stderr, "[N31-PAN-MAC] Starting macOS Bluetooth PAN-NAP bridge...\n");
    @autoreleasepool {
        N31PanNapBridge *bridge = [[N31PanNapBridge alloc] init];
        if (![bridge start]) return 1;
        fprintf(stderr, "[N31-PAN-MAC] Ready! Pair your iPod nano 7G with this Mac in Settings -> General -> Bluetooth.\n");
        [[NSRunLoop currentRunLoop] run];
    }
    return 0;
}
