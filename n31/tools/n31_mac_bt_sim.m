/*
 * n31_mac_bt_sim.m -- macOS Classic Bluetooth Accessory Simulator for N31 Qualification.
 *
 * Publishes three standard Bluetooth profiles simultaneously via macOS IOBluetooth:
 *   1. A2DP Audio Sink (UUID 0x110B, AVDTP L2CAP PSM 0x0019) -- accepts SBC audio streams
 *      and verifies live RTP + SBC (0x9C syncword) media packets from iOS BTServer.
 *   2. HFP Hands-Free Unit (UUID 0x111E, RFCOMM) -- completes SLC AT-command handshake
 *      so iOS recognizes a Bluetooth microphone/headset accessory.
 *   3. PAN-NAP Personal Hotspot (UUID 0x1116, BNEP L2CAP PSM 0x000F) -- bridges Ethernet
 *      frames to n31_pan_router.py (UDP 127.0.0.1:4556) for real Bluetooth internet.
 *
 * Build (CLT only, no Xcode required):
 *   clang -O2 -fobjc-arc -framework Foundation -framework IOBluetooth \
 *         n31/tools/n31_mac_bt_sim.m -o build/n31_mac_bt_sim
 */
#import <Foundation/Foundation.h>
#import <IOBluetooth/IOBluetooth.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>

@interface N31BtAccessorySim : NSObject <IOBluetoothL2CAPChannelDelegate, IOBluetoothRFCOMMChannelDelegate, IOBluetoothDevicePairDelegate> {
    uint8_t _localMac[6];
    uint8_t _remoteMac[6];
    uint64_t _sbcFrames;
    uint64_t _sbcBytes;
    uint64_t _bnepRx;
    uint64_t _bnepTx;
    uint64_t _hfpCmds;
}
@property (nonatomic, strong) IOBluetoothL2CAPChannel *bnepChannel;
@property (nonatomic, strong) IOBluetoothL2CAPChannel *avdtpSigChannel;
@property (nonatomic, strong) IOBluetoothL2CAPChannel *avdtpMediaChannel;
@property (nonatomic, strong) IOBluetoothRFCOMMChannel *hfpChannel;
@property (nonatomic, strong) IOBluetoothUserNotification *bnepNotif;
@property (nonatomic, strong) IOBluetoothUserNotification *avdtpNotif;
@property (nonatomic, strong) IOBluetoothUserNotification *hfpNotif;
@property (nonatomic, strong) IOBluetoothDevicePair *pairer;
@property (nonatomic, assign) int udpFd;
@property (nonatomic, strong) dispatch_source_t udpReadSrc;
- (BOOL)start;
- (void)startPairingWithAddress:(NSString *)addrStr;
@end

@implementation N31BtAccessorySim

static void parseMac(NSString *s, uint8_t out[6]) {
    if (!s) return;
    unsigned m[6] = {0};
    if (sscanf(s.UTF8String, "%x-%x-%x-%x-%x-%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6 ||
        sscanf(s.UTF8String, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
        for (int i = 0; i < 6; i++) out[i] = (uint8_t)m[i];
    }
}

static NSDictionary *sdpUuid16(uint16_t v) {
    uint16_t be = OSSwapHostToBigInt16(v);
    return @{ @"DataElementType": @3, @"DataElementSize": @2,
              @"DataElementValue": [NSData dataWithBytes:&be length:2] };
}
static NSDictionary *sdpUint16(uint16_t v) {
    return @{ @"DataElementType": @1, @"DataElementSize": @2, @"DataElementValue": @((int)v) };
}
static NSDictionary *sdpUint8(uint8_t v) {
    return @{ @"DataElementType": @1, @"DataElementSize": @1, @"DataElementValue": @((int)v) };
}

- (BOOL)start {
    IOBluetoothHostController *hc = [IOBluetoothHostController defaultController];
    NSString *addr = [hc addressAsString];
    parseMac(addr, _localMac);
    NSLog(@"[N31-BT-SIM] Host controller: %@ (%@)", [hc nameAsString] ?: @"Mac", addr ?: @"?");

    /* UDP bridge for PAN-NAP -> n31_pan_router.py (127.0.0.1:4556) */
    self.udpFd = socket(AF_INET, SOCK_DGRAM, 0);
    if (self.udpFd >= 0) {
        fcntl(self.udpFd, F_SETFL, fcntl(self.udpFd, F_GETFL, 0) | O_NONBLOCK);
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(self.udpFd, (struct sockaddr *)&sa, sizeof(sa));
        __weak typeof(self) ws = self;
        self.udpReadSrc = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, self.udpFd, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(self.udpReadSrc, ^{
            typeof(self) s = ws;
            if (!s || !s.bnepChannel) return;
            uint8_t buf[1600];
            for (int i = 0; i < 8; i++) {
                ssize_t r = recv(s.udpFd, buf + 1, sizeof(buf) - 1, 0);
                if (r < 14) break;
                buf[0] = 0x00; /* BNEP_GENERAL_ETHERNET */
                [s.bnepChannel writeAsync:buf length:(UInt16)(r + 1) refcon:NULL];
                s->_bnepTx++;
            }
        });
        dispatch_resume(self.udpReadSrc);
    }

    /* 1. Publish A2DP Audio Sink (0x110B, AVDTP 0x0019) using typed SDP plist dicts */
    NSDictionary *a2dpSdp = @{
        @"0001 - ServiceClassIDList": @[ sdpUuid16(0x110b) ],
        @"0004 - ProtocolDescriptorList": @[
            @[ sdpUuid16(0x0100), sdpUint16(0x0019) ],
            @[ sdpUuid16(0x0019), sdpUint16(0x0102) ],
        ],
        @"0005 - BrowseGroupList": @[ sdpUuid16(0x1002) ],
        @"0009 - BluetoothProfileDescriptorList": @[
            @[ sdpUuid16(0x110d), sdpUint16(0x0102) ],
        ],
        @"0100 - ServiceName*": @"N31 A2DP Audio Sink",
        @"0311 - SupportedFeatures": sdpUint16(0x0001),
    };
    IOBluetoothSDPServiceRecord *a2dpRec = [IOBluetoothSDPServiceRecord publishedServiceRecordWithDictionary:a2dpSdp];
    NSLog(@"[N31-BT-SIM] A2DP Sink SDP: %@", a2dpRec ? @"OK" : @"RESERVED_BY_HOST");

    /* 2. Publish HFP Hands-Free (0x111E + 0x1203, RFCOMM) */
    uint8_t hfpChan = 7;
    NSDictionary *hfpSdp = @{
        @"0001 - ServiceClassIDList": @[ sdpUuid16(0x111e), sdpUuid16(0x1203) ],
        @"0004 - ProtocolDescriptorList": @[
            @[ sdpUuid16(0x0100) ],
            @[ sdpUuid16(0x0003), sdpUint8(hfpChan) ],
        ],
        @"0005 - BrowseGroupList": @[ sdpUuid16(0x1002) ],
        @"0009 - BluetoothProfileDescriptorList": @[
            @[ sdpUuid16(0x111e), sdpUint16(0x0105) ],
        ],
        @"0100 - ServiceName*": @"N31 Hands-Free Mic",
        @"0311 - SupportedFeatures": sdpUint16(0x001f),
    };
    IOBluetoothSDPServiceRecord *hfpRec = [IOBluetoothSDPServiceRecord publishedServiceRecordWithDictionary:hfpSdp];
    BluetoothRFCOMMChannelID actualChan = hfpChan;
    if (hfpRec) [hfpRec getRFCOMMChannelID:&actualChan];
    NSLog(@"[N31-BT-SIM] HFP Hands-Free SDP: %@ (RFCOMM ch=%u)", hfpRec ? @"OK" : @"FAILED", actualChan);

    /* 3. Publish PAN-NAP (0x1116, BNEP 0x000F) */
    NSDictionary *panSdp = @{
        @"0001 - ServiceClassIDList": @[ sdpUuid16(0x1116) ],
        @"0004 - ProtocolDescriptorList": @[
            @[ sdpUuid16(0x0100), sdpUint16(0x000f) ],
            @[ sdpUuid16(0x000f), sdpUint16(0x0100), @[ sdpUint16(0x0800), sdpUint16(0x0806) ] ],
        ],
        @"0005 - BrowseGroupList": @[ sdpUuid16(0x1002) ],
        @"0009 - BluetoothProfileDescriptorList": @[
            @[ sdpUuid16(0x1116), sdpUint16(0x0100) ],
        ],
        @"0100 - ServiceName*": @"Network Access Point",
    };
    IOBluetoothSDPServiceRecord *panRec = [IOBluetoothSDPServiceRecord publishedServiceRecordWithDictionary:panSdp];
    NSLog(@"[N31-BT-SIM] PAN-NAP SDP: %@", panRec ? @"OK" : @"FAILED");

    self.avdtpNotif = [IOBluetoothL2CAPChannel registerForChannelOpenNotifications:self
        selector:@selector(avdtpOpened:channel:) withPSM:0x0019
        direction:kIOBluetoothUserNotificationChannelDirectionIncoming];
    self.bnepNotif = [IOBluetoothL2CAPChannel registerForChannelOpenNotifications:self
        selector:@selector(bnepOpened:channel:) withPSM:0x000f
        direction:kIOBluetoothUserNotificationChannelDirectionIncoming];
    self.hfpNotif = [IOBluetoothRFCOMMChannel registerForChannelOpenNotifications:self
        selector:@selector(hfpOpened:channel:) withChannelID:actualChan
        direction:kIOBluetoothUserNotificationChannelDirectionIncoming];

    NSLog(@"[N31-BT-SIM] Ready! Listening on AVDTP(0x19), BNEP(0x0F), HFP(RFCOMM %u).", actualChan);
    return YES;
}

- (void)avdtpOpened:(IOBluetoothUserNotification *)n channel:(IOBluetoothL2CAPChannel *)ch {
    (void)n;
    [ch setDelegate:self];
    if (!self.avdtpSigChannel) {
        self.avdtpSigChannel = ch;
        NSLog(@"[N31-BT-SIM] AVDTP Signaling OPEN from %@ (%@)", ch.device.name, ch.device.addressString);
    } else {
        self.avdtpMediaChannel = ch;
        NSLog(@"[N31-BT-SIM] AVDTP Media OPEN from %@ (%@)", ch.device.name, ch.device.addressString);
    }
}

- (void)bnepOpened:(IOBluetoothUserNotification *)n channel:(IOBluetoothL2CAPChannel *)ch {
    (void)n;
    parseMac(ch.device.addressString, _remoteMac);
    self.bnepChannel = ch;
    [ch setDelegate:self];
    NSLog(@"[N31-BT-SIM] BNEP PAN OPEN from %@ (%@)", ch.device.name, ch.device.addressString);
}

- (void)hfpOpened:(IOBluetoothUserNotification *)n channel:(IOBluetoothRFCOMMChannel *)ch {
    (void)n;
    self.hfpChannel = ch;
    [ch setDelegate:self];
    IOBluetoothDevice *dev = [ch getDevice];
    NSLog(@"[N31-BT-SIM] HFP RFCOMM OPEN from %@ (%@)", dev.name ?: @"device", dev.addressString ?: @"?");
    /* Send HFP Hands-Free SLC initiation (AT+BRSF) */
    const char *init = "AT+BRSF=23\r";
    [ch writeAsync:(void *)init length:(UInt16)strlen(init) refcon:NULL];
}

- (void)l2capChannelData:(IOBluetoothL2CAPChannel *)ch data:(void *)dataPointer length:(size_t)len {
    const uint8_t *p = (const uint8_t *)dataPointer;
    if (ch == self.avdtpSigChannel && len >= 2) {
        uint8_t hdr = p[0];
        uint8_t tx = hdr & 0xf0u;
        uint8_t sig = p[1] & 0x3fu;
        NSLog(@"[N31-BT-SIM] AVDTP SIG cmd=0x%02x len=%zu", sig, len);
        if (sig == 0x01) { /* DISCOVER */
            uint8_t rsp[4] = { (uint8_t)(tx | 0x02), 0x01, (1u << 2), (0x00u << 4) | (1u << 3) /* Audio Sink */ };
            [ch writeAsync:rsp length:sizeof(rsp) refcon:NULL];
        } else if (sig == 0x02 || sig == 0x0c) { /* GET_CAPABILITIES / GET_ALL_CAPABILITIES */
            uint8_t rsp[] = {
                (uint8_t)(tx | 0x02), sig,
                0x01, 0x00,                         /* Media Transport */
                0x07, 0x06, 0x00, 0x00,             /* Media Codec: Audio, SBC */
                0x3f, 0xff, 0x02, 0x35              /* 44.1/48kHz, all modes, 16 blocks, 8 subbands, bitpool 2..53 */
            };
            [ch writeAsync:rsp length:sizeof(rsp) refcon:NULL];
        } else { /* SET_CONFIG(3), OPEN(6), START(7), CLOSE(8), SUSPEND(9), ABORT(10) */
            uint8_t rsp[2] = { (uint8_t)(tx | 0x02), sig };
            [ch writeAsync:rsp length:sizeof(rsp) refcon:NULL];
            if (sig == 0x07) NSLog(@"[N31-BT-SIM] A2DP STREAM STARTED!");
        }
        return;
    }
    if (ch == self.avdtpMediaChannel && len >= 14) {
        /* RTP header (12 B) + SBC media payload header (1 B) + SBC frames (syncword 0x9C) */
        _sbcFrames++;
        _sbcBytes += len;
        if (_sbcFrames == 1 || (_sbcFrames % 100) == 0) {
            uint8_t syncByte = (len > 13) ? p[13] : 0;
            NSLog(@"[N31-BT-SIM] A2DP AUDIO RX frames=%llu bytes=%llu sbc_sync=0x%02x",
                  (unsigned long long)_sbcFrames, (unsigned long long)_sbcBytes, syncByte);
        }
        return;
    }
    if (ch == self.bnepChannel && len >= 1) {
        uint8_t type = p[0] & 0x7fu;
        if (type == 0x01 && len >= 2) { /* BNEP_CONTROL */
            if (p[1] == 0x01) { /* SETUP_CONNECTION_REQUEST */
                uint8_t rsp[4] = { 0x01, 0x02, 0x00, 0x00 };
                [ch writeAsync:rsp length:4 refcon:NULL];
                NSLog(@"[N31-BT-SIM] BNEP PAN-NAP session ACCEPTED!");
            } else if (p[1] == 0x03) {
                uint8_t rsp[4] = { 0x01, 0x04, 0x00, 0x00 };
                [ch writeAsync:rsp length:4 refcon:NULL];
            } else if (p[1] == 0x05) {
                uint8_t rsp[4] = { 0x01, 0x06, 0x00, 0x00 };
                [ch writeAsync:rsp length:4 refcon:NULL];
            }
            return;
        }
        if (type == 0x00 && len >= 15 && self.udpFd >= 0) {
            struct sockaddr_in dst;
            memset(&dst, 0, sizeof(dst));
            dst.sin_family = AF_INET;
            dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            dst.sin_port = htons(4556);
            sendto(self.udpFd, p + 1, len - 1, 0, (struct sockaddr *)&dst, sizeof(dst));
            _bnepRx++;
            if (_bnepRx == 1 || (_bnepRx % 50) == 0)
                NSLog(@"[N31-BT-SIM] PAN-NAP ETH rx=%llu tx=%llu", (unsigned long long)_bnepRx, (unsigned long long)_bnepTx);
        }
    }
}

- (void)rfcommChannelData:(IOBluetoothRFCOMMChannel *)ch data:(void *)dataPointer length:(size_t)len {
    NSString *s = [[NSString alloc] initWithBytes:dataPointer length:len encoding:NSUTF8StringEncoding];
    _hfpCmds++;
    NSLog(@"[N31-BT-SIM] HFP RX #%llu: %@", (unsigned long long)_hfpCmds,
          [s stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]]);
    if ([s containsString:@"+BRSF:"]) {
        const char *r = "AT+CIND=?\r";
        [ch writeAsync:(void *)r length:(UInt16)strlen(r) refcon:NULL];
    } else if ([s containsString:@"+CIND: ("]) {
        const char *r = "AT+CIND?\r";
        [ch writeAsync:(void *)r length:(UInt16)strlen(r) refcon:NULL];
    } else if ([s containsString:@"+CIND:"]) {
        const char *r = "AT+CMER=3,0,0,1\r";
        [ch writeAsync:(void *)r length:(UInt16)strlen(r) refcon:NULL];
    } else if ([s containsString:@"OK"]) {
        NSLog(@"[N31-BT-SIM] HFP SLC HANDSHAKE OK (Bluetooth Mic Profile Connected!)");
    } else if ([s hasPrefix:@"AT"]) {
        const char *r = "\r\nOK\r\n";
        [ch writeAsync:(void *)r length:(UInt16)strlen(r) refcon:NULL];
    }
}

- (void)l2capChannelClosed:(IOBluetoothL2CAPChannel *)ch {
    if (ch == self.avdtpMediaChannel) self.avdtpMediaChannel = nil;
    else if (ch == self.avdtpSigChannel) self.avdtpSigChannel = nil;
    else if (ch == self.bnepChannel) self.bnepChannel = nil;
}

- (void)rfcommChannelClosed:(IOBluetoothRFCOMMChannel *)ch {
    if (ch == self.hfpChannel) self.hfpChannel = nil;
}

- (void)startPairingWithAddress:(NSString *)addrStr {
    IOBluetoothDevice *dev = [IOBluetoothDevice deviceWithAddressString:addrStr];
    if (!dev) {
        NSLog(@"[N31-BT-SIM] Invalid target BD_ADDR: %@", addrStr);
        return;
    }
    NSLog(@"[N31-BT-SIM] Initiating Classic BT pairing with %@ (alreadyPaired=%d)...",
          addrStr, dev.isPaired ? 1 : 0);
    if (dev.isPaired && [dev respondsToSelector:NSSelectorFromString(@"remove")]) {
        NSLog(@"[N31-BT-SIM] Removing stale host pairing for %@ before fresh pair...", addrStr);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
        [dev performSelector:NSSelectorFromString(@"remove")];
#pragma clang diagnostic pop
        usleep(400000);
        dev = [IOBluetoothDevice deviceWithAddressString:addrStr];
    }
    /* Let IOBluetoothDevicePair establish the authenticated baseband link itself;
     * pre-opening an unauthenticated ACL link stalls SSP replyUserConfirmation on macOS. */
    self.pairer = [IOBluetoothDevicePair pairWithDevice:dev];
    [self.pairer setDelegate:self];
    IOReturn kr = [self.pairer start];
    NSLog(@"[N31-BT-SIM] IOBluetoothDevicePair start -> 0x%08x", kr);
}

- (void)devicePairingStarted:(id)sender {
    (void)sender;
    NSLog(@"[N31-BT-SIM] PAIR_STARTED");
}

- (void)devicePairingConnecting:(id)sender {
    (void)sender;
    NSLog(@"[N31-BT-SIM] PAIR_CONNECTING");
}

- (void)devicePairingConnected:(id)sender {
    (void)sender;
    NSLog(@"[N31-BT-SIM] PAIR_CONNECTED");
}

- (void)devicePairingUserConfirmationRequest:(id)sender numericValue:(BluetoothNumericValue)numericValue {
    NSLog(@"[N31-BT-SIM] PAIR_SSP_CONFIRM passkey=%06u -> auto-accepting YES", (unsigned)numericValue);
    [sender replyUserConfirmation:YES];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.15 * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{
        [sender replyUserConfirmation:YES];
    });
}

- (void)deviceSimplePairingComplete:(id)sender status:(BluetoothHCIEventStatus)status {
    (void)sender;
    NSLog(@"[N31-BT-SIM] PAIR_SSP_COMPLETE status=0x%02x", (unsigned)status);
}

- (void)devicePairingPINCodeRequest:(id)sender {
    NSLog(@"[N31-BT-SIM] PAIR_PIN_REQUEST -> replying 0000");
    BluetoothPINCode pin;
    memset(&pin, 0, sizeof(pin));
    memcpy(pin.data, "0000", 4);
    [sender replyPINCode:4 PINCode:&pin];
}

- (void)devicePairingUserPasskeyNotification:(id)sender passkey:(BluetoothPasskey)passkey {
    (void)sender;
    NSLog(@"[N31-BT-SIM] PAIR_PASSKEY_NOTIF %06u", (unsigned)passkey);
}

- (void)devicePairingFinished:(id)sender error:(IOReturn)error {
    IOBluetoothDevice *dev = [sender device];
    NSLog(@"[N31-BT-SIM] PAIR_FINISHED error=0x%08x paired=%d connected=%d name=%@",
          error, dev.isPaired ? 1 : 0, dev.isConnected ? 1 : 0, dev.name ?: @"?");
}
@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        N31BtAccessorySim *sim = [[N31BtAccessorySim alloc] init];
        if (![sim start]) return 1;
        for (int i = 1; i + 1 < argc; i++) {
            if (strcmp(argv[i], "--pair") == 0) {
                NSString *addr = [NSString stringWithUTF8String:argv[i + 1]];
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.0 * NSEC_PER_SEC)),
                               dispatch_get_main_queue(), ^{
                    [sim startPairingWithAddress:addr];
                });
            }
        }
        [[NSRunLoop currentRunLoop] run];
    }
    return 0;
}
