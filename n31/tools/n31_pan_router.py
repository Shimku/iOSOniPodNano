#!/usr/bin/env python3
"""
n31_pan_router.py -- Zero-root Userland Personal Hotspot Router (ARP + DHCP + ICMP + DNS + TCP NAT)
                     for qualifying iOS 4.2.1 Bluetooth PAN-U + libn31tls.dylib end-to-end.

Receives raw 14-byte-header Ethernet frames over UDP 127.0.0.1:4556 (from NanoEmu BNEP
or macOS IOBluetooth BNEP bridge), assigns 172.20.10.2/28 via DHCP (matching real iPhone
Personal Hotspot!), forwards real DNS queries to 1.1.1.1:53, and proxies real TCP/HTTPS
connections directly to the live internet using standard host sockets.
"""
import os
import select
import socket
import struct
import sys
import time

GW_MAC = bytes([0x02, 0x4E, 0x50, 0x41, 0x44, 0x01])
GW_IP  = socket.inet_aton("172.20.10.1")
CLI_IP = socket.inet_aton("172.20.10.2")
MASK   = socket.inet_aton("255.255.255.240")
DNS_UP = ("1.1.1.1", 53)

def ip_cksum(data: bytes) -> int:
    if len(data) & 1:
        data += b"\x00"
    s = sum(struct.unpack(f"!{len(data)//2}H", data))
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    return (~s) & 0xFFFF

def l4_cksum(src_ip: bytes, dst_ip: bytes, proto: int, payload: bytes) -> int:
    pseudo = src_ip + dst_ip + struct.pack("!BBH", 0, proto, len(payload))
    return ip_cksum(pseudo + payload)

def build_ipv4(src_ip: bytes, dst_ip: bytes, proto: int, payload: bytes, ip_id: int = 1) -> bytes:
    hdr = struct.pack("!BBHHHBBH4s4s",
                      0x45, 0, 20 + len(payload), ip_id & 0xFFFF,
                      0x4000, 64, proto, 0, src_ip, dst_ip)
    ck = ip_cksum(hdr)
    hdr = hdr[:10] + struct.pack("!H", ck) + hdr[12:]
    return hdr + payload

def build_eth(dst_mac: bytes, src_mac: bytes, ethertype: int, payload: bytes) -> bytes:
    return dst_mac + src_mac + struct.pack("!H", ethertype) + payload

class TcpFlow:
    def __init__(self, key, src_ip, sport, dst_ip, dport, cli_mac, cli_seq):
        self.key = key
        self.src_ip = src_ip
        self.sport = sport
        self.dst_ip = dst_ip
        self.dport = dport
        self.cli_mac = cli_mac
        self.cli_next = (cli_seq + 1) & 0xFFFFFFFF
        self.srv_seq = int(time.time() * 1000) & 0x7FFFFFFF
        self.state = "CONNECTING"
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setblocking(False)
        self.tx_buf = bytearray()
        self.last_active = time.time()
        self.fin_sent = False
        dst_s = socket.inet_ntoa(dst_ip)
        print(f"[PAN-TCP] CONNECT -> {dst_s}:{dport} (sport={sport})", flush=True)
        try:
            self.sock.connect((dst_s, dport))
            self.connected = True
        except BlockingIOError:
            self.connected = False
        except OSError as e:
            print(f"[PAN-TCP] connect err {dst_s}:{dport}: {e}", flush=True)
            self.state = "DEAD"

    def make_tcp(self, flags: int, data: bytes = b"") -> bytes:
        hdr = struct.pack("!HHIIBBHHH",
                          self.dport, self.sport,
                          self.srv_seq & 0xFFFFFFFF,
                          self.cli_next & 0xFFFFFFFF,
                          (5 << 4), flags, 32768, 0, 0)
        seg = hdr + data
        ck = l4_cksum(self.dst_ip, self.src_ip, 6, seg)
        seg = seg[:16] + struct.pack("!H", ck) + seg[18:]
        ip_pkt = build_ipv4(self.dst_ip, self.src_ip, 6, seg)
        return build_eth(self.cli_mac, GW_MAC, 0x0800, ip_pkt)

    def close(self):
        self.state = "DEAD"
        try:
            self.sock.close()
        except Exception:
            pass

def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 4556
    usock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    usock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    usock.bind(("127.0.0.1", port))
    usock.setblocking(False)
    print(f"[PAN-ROUTER] Listening on UDP 127.0.0.1:{port} (GW 172.20.10.1 -> Client 172.20.10.2)", flush=True)

    peer_addr = None
    cli_mac = None
    flows = {}          # (src_ip, sport, dst_ip, dport) -> TcpFlow
    dns_pending = {}    # dns_sock -> (cli_mac, src_ip, sport, dst_ip, dport, ts)

    def send_eth(frame: bytes):
        if peer_addr:
            try:
                usock.sendto(frame, peer_addr)
            except OSError:
                pass

    while True:
        rlist = [usock] + list(dns_pending.keys())
        wlist = []
        for fl in list(flows.values()):
            if fl.state == "DEAD":
                del flows[fl.key]
                continue
            if fl.state == "CONNECTING":
                wlist.append(fl.sock)
            elif fl.state == "ESTABLISHED":
                rlist.append(fl.sock)
                if fl.tx_buf:
                    wlist.append(fl.sock)

        rdy_r, rdy_w, _ = select.select(rlist, wlist, [], 0.05)

        # 1. Handle incoming Ethernet frame from BNEP peer
        if usock in rdy_r:
            while True:
                try:
                    frame, addr = usock.recvfrom(2048)
                except BlockingIOError:
                    break
                peer_addr = addr
                if len(frame) < 14:
                    continue
                dst_m, src_m, eth = frame[0:6], frame[6:12], struct.unpack("!H", frame[12:14])[0]
                cli_mac = src_m
                body = frame[14:]

                # --- ARP ---
                if eth == 0x0806 and len(body) >= 28:
                    htype, ptype, hlen, plen, oper = struct.unpack("!HHBBH", body[:8])
                    sha, spa, tha, tpa = body[8:14], body[14:18], body[18:24], body[24:28]
                    if oper == 1 and tpa == GW_IP:
                        rep = struct.pack("!HHBBH6s4s6s4s", 1, 0x0800, 6, 4, 2, GW_MAC, GW_IP, sha, spa)
                        send_eth(build_eth(sha, GW_MAC, 0x0806, rep))
                        print("[PAN-ARP] Replied Who-Has 172.20.10.1", flush=True)
                    continue

                if eth != 0x0800 or len(body) < 20:
                    continue
                ihl = (body[0] & 0x0F) * 4
                total_len = struct.unpack("!H", body[2:4])[0]
                proto = body[9]
                src_ip, dst_ip = body[12:16], body[16:20]
                l4 = body[ihl:total_len]

                # --- ICMP Echo ---
                if proto == 1 and len(l4) >= 8 and l4[0] == 8 and dst_ip == GW_IP:
                    rep = b"\x00\x00\x00\x00" + l4[4:]
                    ck = ip_cksum(rep)
                    rep = rep[:2] + struct.pack("!H", ck) + rep[4:]
                    send_eth(build_eth(src_m, GW_MAC, 0x0800, build_ipv4(GW_IP, src_ip, 1, rep)))
                    print("[PAN-ICMP] Echo reply to client", flush=True)
                    continue

                # --- UDP (DHCP & DNS) ---
                if proto == 17 and len(l4) >= 8:
                    sport, dport, ulen, _ = struct.unpack("!HHHH", l4[:8])
                    upay = l4[8:ulen]
                    if dport == 67 and len(upay) >= 240:
                        # DHCP Discover / Request
                        xid = upay[4:8]
                        chaddr = upay[28:34]
                        msg_type = 0
                        i = 240
                        while i < len(upay):
                            opt = upay[i]
                            if opt == 255: break
                            if opt == 0: i += 1; continue
                            if i + 1 >= len(upay): break
                            olen = upay[i + 1]
                            if opt == 53 and olen >= 1:
                                msg_type = upay[i + 2]
                            i += 2 + olen
                        if msg_type in (1, 3):
                            reply_type = 2 if msg_type == 1 else 5
                            bootp = bytearray(236)
                            bootp[0] = 2          # BOOTREPLY
                            bootp[1] = 1          # Ethernet
                            bootp[2] = 6          # HLEN
                            bootp[4:8] = xid
                            bootp[16:20] = CLI_IP # yiaddr
                            bootp[20:24] = GW_IP  # siaddr
                            bootp[28:34] = chaddr
                            opts = bytearray(b"\x63\x82\x53\x63")
                            opts += bytes([53, 1, reply_type])
                            opts += bytes([54, 4]) + GW_IP
                            opts += bytes([51, 4, 0, 0, 0x0E, 0x10]) # 3600s lease
                            opts += bytes([1, 4]) + MASK
                            opts += bytes([3, 4]) + GW_IP
                            opts += bytes([6, 4]) + GW_IP
                            opts += bytes([255])
                            dhcp_pkt = bytes(bootp) + bytes(opts)
                            uhdr = struct.pack("!HHHH", 67, 68, 8 + len(dhcp_pkt), 0)
                            useg = uhdr + dhcp_pkt
                            bcast = (upay[10] & 0x80) != 0
                            dst_ip_r = b"\xff\xff\xff\xff" if bcast else CLI_IP
                            dst_mac_r = b"\xff\xff\xff\xff\xff\xff" if bcast else src_m
                            uck = l4_cksum(GW_IP, dst_ip_r, 17, useg)
                            useg = useg[:6] + struct.pack("!H", uck) + useg[8:]
                            ip_pkt = build_ipv4(GW_IP, dst_ip_r, 17, useg)
                            send_eth(build_eth(dst_mac_r, GW_MAC, 0x0800, ip_pkt))
                            print(f"[PAN-DHCP] Sent {'OFFER' if reply_type==2 else 'ACK'} -> 172.20.10.2 ({'bcast' if bcast else 'unicast'})", flush=True)
                        continue

                    if dport == 53:
                        ds = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                        ds.setblocking(False)
                        try:
                            ds.sendto(upay, DNS_UP)
                            dns_pending[ds] = (src_m, src_ip, sport, dst_ip, dport, time.time())
                            print(f"[PAN-DNS] Forwarded {len(upay)}B query -> 1.1.1.1:53", flush=True)
                        except OSError:
                            ds.close()
                        continue

                # --- TCP NAT ---
                if proto == 6 and len(l4) >= 20:
                    sport, dport, seq, ack, off_b, flags, win = struct.unpack("!HHIIBBH", l4[:16])
                    doff = (off_b >> 4) * 4
                    data = l4[doff:]
                    key = (src_ip, sport, dst_ip, dport)
                    fl = flows.get(key)
                    if (flags & 0x02) and not (flags & 0x10):  # SYN
                        if fl:
                            fl.close()
                        fl = TcpFlow(key, src_ip, sport, dst_ip, dport, src_m, seq)
                        if fl.state != "DEAD":
                            flows[key] = fl
                            if fl.connected:
                                fl.state = "ESTABLISHED"
                                send_eth(fl.make_tcp(0x12)) # SYN-ACK
                                fl.srv_seq = (fl.srv_seq + 1) & 0xFFFFFFFF
                    elif fl:
                        fl.last_active = time.time()
                        if flags & 0x04:  # RST
                            print(f"[PAN-TCP] RST from client sport={sport} dport={dport}", flush=True)
                            fl.close()
                        else:
                            if data and seq == fl.cli_next:
                                fl.tx_buf.extend(data)
                                fl.cli_next = (fl.cli_next + len(data)) & 0xFFFFFFFF
                                send_eth(fl.make_tcp(0x10)) # ACK
                                print(f"[PAN-TCP] CLI->SRV {len(data)}B sport={sport} dport={dport}", flush=True)
                            elif data:
                                print(f"[PAN-TCP] OOO data {len(data)}B seq={seq} exp={fl.cli_next}", flush=True)
                                send_eth(fl.make_tcp(0x10))
                            if flags & 0x01:  # FIN
                                fl.cli_next = (fl.cli_next + 1) & 0xFFFFFFFF
                                send_eth(fl.make_tcp(0x11)) # FIN-ACK
                                fl.srv_seq = (fl.srv_seq + 1) & 0xFFFFFFFF
                                fl.close()

        # 2. Handle DNS replies
        now = time.time()
        for ds in list(dns_pending.keys()):
            if ds in rdy_r:
                try:
                    ans, _ = ds.recvfrom(2048)
                    cmac, cip, cport, dip, dport, _ = dns_pending.pop(ds)
                    uhdr = struct.pack("!HHHH", dport, cport, 8 + len(ans), 0)
                    useg = uhdr + ans
                    uck = l4_cksum(dip, cip, 17, useg)
                    useg = useg[:6] + struct.pack("!H", uck) + useg[8:]
                    send_eth(build_eth(cmac, GW_MAC, 0x0800, build_ipv4(dip, cip, 17, useg)))
                    print(f"[PAN-DNS] Delivered {len(ans)}B DNS reply to client", flush=True)
                except OSError:
                    dns_pending.pop(ds, None)
                ds.close()
            elif now - dns_pending[ds][5] > 5.0:
                dns_pending.pop(ds, None)
                ds.close()

        # 3. Handle TCP socket writable / readable
        for fl in list(flows.values()):
            if fl.state == "CONNECTING" and fl.sock in rdy_w:
                err = fl.sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
                if err == 0:
                    fl.state = "ESTABLISHED"
                    send_eth(fl.make_tcp(0x12)) # SYN-ACK
                    fl.srv_seq = (fl.srv_seq + 1) & 0xFFFFFFFF
                else:
                    send_eth(fl.make_tcp(0x14)) # RST-ACK
                    fl.close()
                continue

            if fl.state == "ESTABLISHED":
                if fl.tx_buf and fl.sock in rdy_w:
                    try:
                        n = fl.sock.send(fl.tx_buf)
                        del fl.tx_buf[:n]
                        fl.last_active = now
                    except OSError:
                        send_eth(fl.make_tcp(0x14))
                        fl.close()
                        continue
                if fl.sock in rdy_r:
                    try:
                        chunk = fl.sock.recv(900)
                    except BlockingIOError:
                        chunk = None
                    except OSError:
                        chunk = b""
                    if chunk:
                        fl.last_active = now
                        send_eth(fl.make_tcp(0x18, chunk)) # PSH-ACK
                        fl.srv_seq = (fl.srv_seq + len(chunk)) & 0xFFFFFFFF
                        print(f"[PAN-TCP] SRV->CLI {len(chunk)}B sport={fl.sport} dport={fl.dport}", flush=True)
                    elif chunk == b"":
                        send_eth(fl.make_tcp(0x11)) # FIN-ACK
                        fl.srv_seq = (fl.srv_seq + 1) & 0xFFFFFFFF
                        fl.close()
                elif now - fl.last_active > 30.0:
                    fl.close()

if __name__ == "__main__":
    main()
