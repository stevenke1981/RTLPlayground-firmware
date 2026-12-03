#!/usr/bin/env python3
"""Check on a real switch what the host tests cannot: MAC ageing, loop
detection, QoS registers, port security and the SNMP agent.

    hwcheck.py 192.168.1.199 info
    hwcheck.py 192.168.1.199 snmp age qos
    hwcheck.py 192.168.1.199 loop --loop-ports 5,6
    hwcheck.py 192.168.1.199 psec --psec-port 4

Set RTLP_PASSWORD or enter the password at the prompt. Every check puts back
what it changed, in the running configuration only: nothing is saved to
flash, so a reboot also restores the saved state. The results go to the
screen and to hwcheck_<date>_<time>.log in the current directory.

"loop" and "psec" need cables moved by hand and ask before each step. Never
name the port this computer reaches the switch through.

Exit status is 0 when every check that ran passed, 1 otherwise.
"""

import argparse
import getpass
import json
import os
import random
import re
import socket
import string
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwupdate  # noqa: E402  (same folder, login and requests)


class Log:
    """Writes to the screen and to the log file; hides the SNMP community."""

    def __init__(self, path):
        self.file = open(path, "a", encoding="utf-8")
        self.path = path
        self.secrets = []
        self.results = []

    def __call__(self, text=""):
        for s in self.secrets:
            text = text.replace(s, "***")
        print(text, flush=True)
        self.file.write(text + "\n")
        self.file.flush()

    def result(self, name, ok, detail):
        word = {True: "PASS", False: "FAIL", None: "INFO"}[ok]
        self.results.append((name, word, detail))
        self(f"  [{word}] {name}: {detail}")


class Switch:
    def __init__(self, host, password):
        self.fw = fwupdate.FirmwareUpdater(host, password, timeout=10)

    def get(self, path):
        status, _, body = self.fw._request("GET", path)
        if status != 200:
            raise fwupdate.Failure(f"GET {path} returned HTTP {status}")
        return json.loads(body)

    def cmd(self, line, must=True):
        status, _, body = self.fw._request("POST", "/cmd", line.encode("ascii"),
                                           content_type="text/plain")
        text = body.decode("ascii", "replace").strip()
        if must and status != 200:
            raise fwupdate.Failure(f"'{line.split()[0]} ...' failed: {text.splitlines()[:1]}")
        return status, text

    def reg(self, addr):
        status, text = self.cmd(f"regget {addr:04x}", must=False)
        if status != 200:
            return None
        m = re.search(r"VAL:\s*(?:0x)?([0-9a-fA-F]+)", text)
        return int(m.group(1), 16) if m else None

    def l2_table(self):
        """Every entry of /l2.json, paged as the web page does."""
        entries, seen, idx = [], set(), 0
        for _ in range(140):
            page = self.get(f"/l2.json?idx={idx}")
            if not page:
                break
            wrapped = False
            for e in page:
                n = int(e["idx"], 16)
                if n in seen:
                    wrapped = True
                    continue
                seen.add(n)
                e["mac"] = e["mac"].lower()
                entries.append(e)
            if wrapped:
                break
            idx = int(page[-1]["idx"], 16) + 1
        return entries


def own_macs():
    macs = set()
    try:
        out = subprocess.run(["getmac", "/fo", "csv", "/nh"], capture_output=True,
                             text=True, timeout=10).stdout
        macs.update(m.lower().replace("-", ":") for m in re.findall(r"(?:[0-9A-F]{2}-){5}[0-9A-F]{2}", out, re.I))
    except (OSError, subprocess.SubprocessError):
        pass
    for d in ("/sys/class/net",):
        if os.path.isdir(d):
            for n in os.listdir(d):
                try:
                    macs.add(open(f"{d}/{n}/address").read().strip().lower())
                except OSError:
                    pass
    return macs


def arp_table():
    """IP -> MAC from the operating system's ARP cache."""
    try:
        out = subprocess.run(["arp", "-a"], capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.SubprocessError):
        return {}
    table = {}
    for ip, mac in re.findall(r"(\d+\.\d+\.\d+\.\d+)\s+((?:[0-9a-f]{2}[-:]){5}[0-9a-f]{2})", out, re.I):
        table[ip] = mac.lower().replace("-", ":")
    return table


def ping(ip):
    flag = "-n" if os.name == "nt" else "-c"
    return subprocess.run(["ping", flag, "1", ip], capture_output=True, timeout=10).returncode == 0


def mgmt_port(sw):
    mine = own_macs()
    for e in sw.l2_table():
        if e["mac"] in mine and e.get("port"):
            return int(e["port"])
    return None


def ask(log, question):
    log(f"  >> {question}")
    answer = input("     ").strip().lower()
    log(f"     answer: {answer}")
    return answer


# ---------------------------------------------------------------- info

def check_info(sw, log, args):
    log("== info")
    info = sw.fw.status()
    log("  " + fwupdate.FirmwareUpdater.describe(info))
    try:
        head = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True,
                              text=True, cwd=os.path.dirname(os.path.abspath(__file__))).stdout.strip()
    except OSError:
        head = ""
    ver = info.get("sw_ver", "")
    m = re.search(r"-([0-9a-f]{7,})", ver)
    if head and m:
        # Commits that change only docs or tools leave the firmware as it was.
        same = subprocess.run(["git", "diff", "--quiet", m.group(1), "HEAD", "--", ":(top)",
                               ":(top,exclude)doc", ":(top,exclude)tools", ":(top,exclude,glob)**/*.md"],
                              cwd=os.path.dirname(os.path.abspath(__file__))).returncode == 0
        log.result("firmware matches this checkout", same,
                   f"switch {ver}, checkout {head}" + ("" if same else ": flash the current build"))
    elif head:
        log.result("firmware matches this checkout", False, f"switch {ver}, checkout {head}")
    for path in ("/l2cfg.json", "/loop.json", "/qos.json"):
        try:
            sw.get(path)
            log.result(f"{path} served", True, "yes")
        except (fwupdate.Failure, ValueError) as e:
            log.result(f"{path} served", False, str(e))
    log(f"  management port (where this computer is learned): {mgmt_port(sw)}")


# ---------------------------------------------------------------- age

def check_age(sw, log, args):
    """Is L2_AGE_CTRL really seconds x 5? Set 10 s and time an idle host."""
    log("== MAC ageing")
    cfg = sw.get("/l2cfg.json")
    orig = int(cfg["age"])
    log(f"  current: age {orig} s, register {cfg['ageraw']}")
    try:
        for sec in (10, 300):
            sw.cmd(f"l2 age {sec}")
            raw = int(sw.get("/l2cfg.json")["ageraw"], 16)
            log(f"  l2 age {sec} -> register 0x{raw:x}")
        sw.cmd("l2 age 10")
        mine = own_macs()
        arp = arp_table()
        table = {e["mac"]: e for e in sw.l2_table() if e.get("type") == "l"}
        peers = [(ip, mac) for ip, mac in arp.items()
                 if mac in table and mac not in mine and ip != args.host][:args.peers]
        if args.peer:
            peers = [(args.peer, arp.get(args.peer, ""))] + peers
        if not peers:
            log.result("ageing time", None, "no idle host found (needs a host in both the ARP cache "
                       "and the learned table); give one with --peer IP")
        times = []
        for ip, mac in peers:
            if not ping(ip):
                log(f"  {ip}: no ping reply, skipped")
                continue
            mac = mac or arp_table().get(ip, "")
            if mac not in {e["mac"] for e in sw.l2_table()}:
                log(f"  {ip}: MAC {mac or '?'} not in the learned table, skipped")
                continue
            t0 = time.monotonic()
            gone = None
            while time.monotonic() - t0 < args.age_wait:
                time.sleep(1)
                if mac not in {e["mac"] for e in sw.l2_table()}:
                    gone = time.monotonic() - t0
                    break
            if gone is None:
                log(f"  {ip} ({mac}): still learned after {args.age_wait} s (host not idle?)")
            else:
                log(f"  {ip} ({mac}): aged out {gone:.0f} s after its last reply")
                times.append(gone)
        if times:
            best = min(times)
            # One ageing step lies between T and 2T after the last frame.
            log.result("ageing time, set 10 s", 8 <= best <= 25,
                       f"shortest {best:.0f} s (expect 10-20 s if the register is seconds x 5)")
    finally:
        if 10 <= orig <= 13107:
            sw.cmd(f"l2 age {orig}")
            log(f"  restored l2 age {orig}")
        else:
            log(f"  ageing was {orig} s, outside 10-13107: not restored, reboot to restore")


# ---------------------------------------------------------------- loop

def check_loop(sw, log, args):
    log("== loop detection")
    if not args.loop_ports:
        log.result("loop detection", None, "skipped: give --loop-ports A,B (two spare ports)")
        return
    a, b = args.loop_ports
    mgmt = mgmt_port(sw)
    if mgmt in (a, b):
        log.result("loop detection", False, f"port {mgmt} carries this computer: choose other ports")
        return
    orig = sw.get("/loop.json")
    log(f"  current: on={orig['on']} interval={orig['interval']} recover={orig['recover']} stp={orig['stp']}")
    if orig["stp"]:
        log("  STP is on: it may block the loop before loop detection does. Then this")
        log("  test shows STP, not loop detection; turn STP off for a clean result.")
    log("  A cable between two ports makes a real loop. If loop detection does not")
    log("  block it, broadcasts circulate and the network may stall: pull the cable")
    log("  at once when this script says so, or when the web page stops answering.")
    if ask(log, f"Type yes to start, with ports {a} and {b} free of other cables:") != "yes":
        log.result("loop detection", None, "skipped by the operator")
        return
    try:
        sw.cmd("loopdet interval 2")
        sw.cmd("loopdet recover 0")
        sw.cmd("loopdet on")
        ask(log, f"Connect ONE cable between port {a} and port {b}, then press Enter.")
        t0 = time.monotonic()
        blocked = None
        while time.monotonic() - t0 < 20:
            time.sleep(0.5)
            try:
                st = sw.get("/loop.json")
            except (OSError, fwupdate.Failure, ValueError) as e:
                log(f"  {time.monotonic() - t0:4.1f} s: no answer ({e.__class__.__name__})")
                continue
            hit = [p for p in st["ports"] if p.get("blocked")]
            if hit:
                blocked = (time.monotonic() - t0, hit)
                break
        if blocked:
            log.result("loop blocked", True, f"after {blocked[0]:.1f} s: {blocked[1]}")
        else:
            log.result("loop blocked", False, "nothing blocked in 20 s: PULL THE CABLE NOW")
        ask(log, "Remove the cable, then press Enter.")
        sw.cmd("loopdet clear")
        st = sw.get("/loop.json")
        log.result("loopdet clear", not any(p.get("blocked") for p in st["ports"]), "ports released")
        if blocked and ask(log, "Did the web page and the network keep working during the test? (y/n)") != "y":
            log.result("traffic during the loop", False, "operator saw an outage")
    finally:
        sw.cmd(f"loopdet interval {orig['interval']}", must=False)
        sw.cmd(f"loopdet recover {orig['recover']}", must=False)
        sw.cmd("loopdet on" if orig["on"] else "loopdet off", must=False)
        log("  restored loopdet settings")


# ---------------------------------------------------------------- qos

def check_qos(sw, log, args):
    log("== QoS")
    info = sw.fw.status()
    up = int(info.get("uptime", "0x0"), 16)
    q = sw.get("/qos.json")
    log(f"  /qos.json, {up} s after boot: {json.dumps(q)}")
    for name, addr in (("PRI_WEIGHT", 0x5198), ("PORT_WEIGHT_SEL", 0x51a0), ("PORT_PRI", 0x5170),
                       ("PORT_PRI_DUP", 0x674c), ("DOT1Q_PRI_REMAP", 0x5174), ("QID_TO_PRI", 0x51a4)):
        v = sw.reg(addr)
        log(f"  {name:16} 0x{addr:04x} = {'?' if v is None else f'0x{v:08x}'}")
    log.result("power-on values recorded", None, "compare with the SDK defaults" if up < 600
               else "switch has run > 10 min: values may not be the power-on ones")
    mgmt = mgmt_port(sw)
    ports = {p["port"]: p["log"] for p in q["ports"]}
    port = args.qos_port or next((p for p in ports if p != mgmt), None)
    if port not in ports:
        log.result("port priority write", None, "no spare port")
        return
    log_port = ports[port]
    pp0 = int(q["pp"], 16)
    old = (pp0 >> (3 * log_port)) & 7
    new = 5 if old != 5 else 3
    p1_0 = int(q["p1"], 16)
    p1_digits = "".join(str((p1_0 >> (4 * i)) & 7) for i in range(8))
    try:
        sw.cmd(f"qos pri {port} {new}")
        pp = int(sw.get("/qos.json")["pp"], 16)
        got = (pp >> (3 * log_port)) & 7
        dup = sw.reg(0x674c)
        log.result(f"qos pri {port} {new} read back", got == new,
                   f"PORT_PRI field {got}, PORT_PRI 0x{pp:08x}, PORT_PRI_DUP "
                   f"{'?' if dup is None else f'0x{dup:08x}'}")
        sw.cmd("qos 1p 76543210")
        p1 = int(sw.get("/qos.json")["p1"], 16)
        digits = "".join(str((p1 >> (4 * i)) & 7) for i in range(8))
        log.result("qos 1p 76543210 read back", digits == "76543210", f"register 0x{p1:08x}")
    finally:
        sw.cmd(f"qos pri {port} {old}", must=False)
        sw.cmd(f"qos 1p {p1_digits}", must=False)
        log(f"  restored qos pri {port} {old}, qos 1p {p1_digits}")
    log("  Not checked here: which queue is served first under load (needs a traffic generator).")


# ---------------------------------------------------------------- psec

def check_psec(sw, log, args):
    log("== port security")
    port = args.psec_port
    if not port:
        log.result("port security", None, "skipped: give --psec-port P (a spare port)")
        return
    if port == mgmt_port(sw):
        log.result("port security", False, f"port {port} carries this computer: choose another port")
        return
    act = sw.reg(0x4f80)
    log(f"  action register 0x4f80 = {'?' if act is None else f'0x{act:08x}'}")

    def state():
        ps = sw.get("/l2cfg.json")["psec"]
        return next((p for p in ps["ports"] if p["port"] == port), None)

    log(f"  before: {state()}")
    try:
        sw.cmd(f"psec {port} 1")
        log(f"  psec {port} 1: {state()}")
        ask(log, f"Connect device A to port {port} and let it send (e.g. ping the switch). Press Enter.")
        log(f"  with A: {state()}")
        ask(log, f"Now connect device B to port {port} too (through a small unmanaged switch), "
            "and let B ping something. Press Enter after 10 s.")
        st = state()
        log(f"  with A and B: {st}")
        log.result("limit reached", bool(st and st.get("full")), f"count {st and st.get('count')}")
        b_ok = ask(log, "Did B reach the network? (y = forwarded, n = dropped, ? = unsure)")
        log.result("action at the limit", None,
                   {"y": "B forwarded", "n": "B dropped"}.get(b_ok, "not observed")
                   + f", register 0x4f80 = {act if act is None else f'0x{act:08x}'}")
    finally:
        sw.cmd(f"psec {port} off", must=False)
        st = state()
        log(f"  psec {port} off: {st}")
        log.result("count after off", None, f"{st}")


# ---------------------------------------------------------------- snmp

def tlv(tag, val):
    n = len(val)
    if n < 0x80:
        head = bytes([n])
    elif n < 0x100:
        head = bytes([0x81, n])
    else:
        head = bytes([0x82]) + n.to_bytes(2, "big")
    return bytes([tag]) + head + val


def ber_int(v):
    return tlv(0x02, v.to_bytes(max(1, (v.bit_length() + 8) // 8), "big", signed=True))


def ber_oid(oid):
    p = [int(x) for x in oid.split(".")]
    out = bytearray([40 * p[0] + p[1]])
    for n in p[2:]:
        chunk = [n & 0x7f]
        n >>= 7
        while n:
            chunk.insert(0, 0x80 | (n & 0x7f))
            n >>= 7
        out += bytes(chunk)
    return tlv(0x06, bytes(out))


def ber_read(buf, pos):
    tag, length = buf[pos], buf[pos + 1]
    pos += 2
    if length & 0x80:
        n = length & 0x7f
        length = int.from_bytes(buf[pos:pos + n], "big")
        pos += n
    return tag, buf[pos:pos + length], pos + length


def oid_str(b):
    parts, v = [b[0] // 40, b[0] % 40], 0
    for x in b[1:]:
        v = (v << 7) | (x & 0x7f)
        if not x & 0x80:
            parts.append(v)
            v = 0
    return ".".join(map(str, parts))


def snmp_value(tag, raw):
    if tag == 0x04:
        txt = raw.decode("ascii", "replace")
        return txt if txt.isprintable() else raw.hex(":")
    if tag in (0x02, 0x41, 0x42, 0x43, 0x46):
        return int.from_bytes(raw, "big", signed=(tag == 0x02))
    if tag == 0x06:
        return oid_str(raw)
    return {0x05: "NULL", 0x80: "noSuchObject", 0x81: "noSuchInstance",
            0x82: "endOfMibView"}.get(tag, f"tag 0x{tag:02x} {raw.hex()}")


class Snmp:
    GET, NEXT, BULK, SET = 0xa0, 0xa1, 0xa5, 0xa3

    def __init__(self, host, community, version=1):
        self.host, self.community, self.version = host, community.encode(), version
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.settimeout(2)
        self.rid = random.randint(1, 1 << 30)

    def request(self, pdu, oids, value=b"\x05\x00", community=None, reps=(0, 0)):
        self.rid += 1
        vbs = b"".join(tlv(0x30, ber_oid(o) + value) for o in oids)
        body = ber_int(self.rid) + ber_int(reps[0]) + ber_int(reps[1]) + tlv(0x30, vbs)
        msg = tlv(0x30, ber_int(self.version) + tlv(0x04, community or self.community) + tlv(pdu, body))
        self.sock.sendto(msg, (self.host, 161))
        try:
            data, _ = self.sock.recvfrom(2048)
        except socket.timeout:
            return None
        _, m, _ = ber_read(data, 0)
        _, _, p = ber_read(m, 0)
        _, _, p = ber_read(m, p)
        ptag, pdu_body, _ = ber_read(m, p)
        _, rid, q = ber_read(pdu_body, 0)
        _, err, q = ber_read(pdu_body, q)
        _, idx, q = ber_read(pdu_body, q)
        _, vbl, _ = ber_read(pdu_body, q)
        out, r = [], 0
        while r < len(vbl):
            _, vb, r = ber_read(vbl, r)
            _, o, s = ber_read(vb, 0)
            vt, vv, _ = ber_read(vb, s)
            out.append((oid_str(o), vt, snmp_value(vt, vv)))
        return {"err": int.from_bytes(err, "big"), "idx": int.from_bytes(idx, "big"),
                "vbs": out, "rid_ok": int.from_bytes(rid, "big") == self.rid, "size": len(data)}


def snmp_state(sw):
    _, text = sw.cmd("snmp")
    on = bool(re.search(r":\s*on\b", text))
    m = re.search(r"Community:\s*(\S+)", text)
    return on, (m.group(1) if m else "public")


def check_snmp(sw, log, args):
    log("== SNMP")
    was_on, old_comm = snmp_state(sw)
    log.secrets.append(old_comm)
    comm = "hw_" + "".join(random.choice(string.ascii_lowercase + string.digits) for _ in range(8))
    log.secrets.append(comm)
    log(f"  current: {'on' if was_on else 'off'}")
    sys_oid = "1.3.6.1.2.1.1"
    try:
        sw.cmd(f"snmp community {comm}")
        if not was_on:
            sw.cmd("snmp on")
        c2, c1 = Snmp(args.host, comm, 1), Snmp(args.host, comm, 0)
        r = c2.request(Snmp.GET, [sys_oid + ".1.0", sys_oid + ".3.0", sys_oid + ".5.0"])
        log.result("v2c GET sysDescr/sysUpTime/sysName", bool(r and r["err"] == 0 and r["rid_ok"]),
                   r and str(r["vbs"]))
        r1 = c1.request(Snmp.GET, [sys_oid + ".1.0"])
        log.result("v1 GET sysDescr", bool(r1 and r1["err"] == 0), r1 and str(r1["vbs"]))
        bad = c2.request(Snmp.GET, [sys_oid + ".1.0"], community=b"wrong_" + comm.encode())
        log.result("wrong community ignored", bad is None, "no reply" if bad is None else str(bad))
        rs = c2.request(Snmp.SET, [sys_oid + ".5.0"], value=tlv(0x04, b"x"))
        log.result("SET refused", bool(rs and rs["err"] != 0), rs and f"error-status {rs['err']}")
        # Walk
        oid, walked, t0 = "1.3.6.1.2.1", [], time.monotonic()
        for _ in range(args.walk_max):
            r = c2.request(Snmp.NEXT, [oid])
            if not r or r["err"] or not r["vbs"] or r["vbs"][0][1] == 0x82:
                break
            noid = r["vbs"][0][0]
            if [int(x) for x in noid.split(".")] <= [int(x) for x in oid.split(".")]:
                log.result("walk order", False, f"{noid} does not follow {oid}")
                break
            oid = noid
            walked.append(r["vbs"][0])
        log.result("walk", len(walked) > 10, f"{len(walked)} objects in {time.monotonic() - t0:.1f} s")
        for o, _, v in walked:
            if not o.startswith("1.3.6.1.2.1.2.2.1.") or o.split(".")[10] in ("1", "2", "3", "5", "8"):
                log(f"    {o} = {v}")
        rb = c2.request(Snmp.BULK, [sys_oid], reps=(0, 10))
        log.result("v2c GETBULK", bool(rb and rb["err"] == 0 and rb["vbs"]),
                   rb and f"{len(rb['vbs'])} varbinds, {rb['size']} bytes")
        # Counters move with traffic
        in_oid = "1.3.6.1.2.1.2.2.1.10"
        before = {o: v for o, _, v in walked if o.startswith(in_oid + ".")}
        for _ in range(20):
            sw.get("/information.json")
        after = {}
        for o in before:
            r = c2.request(Snmp.GET, [o])
            if r and r["vbs"]:
                after[o] = r["vbs"][0][2]
        moved = [o for o in before if isinstance(after.get(o), int) and after[o] > before[o]]
        log.result("ifInOctets counts traffic", bool(moved), f"increased on {[o.rsplit('.', 1)[1] for o in moved]}")
        log("  Compare ifSpeed (…2.2.1.5) with the link speeds on the web page, also for 2.5G/10G ports.")
    finally:
        sw.cmd(f"snmp community {old_comm}", must=False)
        if not was_on:
            sw.cmd("snmp off", must=False)
        log("  restored the community and the on/off state")


CHECKS = {"info": check_info, "snmp": check_snmp, "age": check_age, "qos": check_qos,
          "loop": check_loop, "psec": check_psec}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("host")
    ap.add_argument("checks", nargs="*", default=["info"], choices=list(CHECKS) + ["all"])
    ap.add_argument("-p", "--password", default=os.getenv("RTLP_PASSWORD"))
    ap.add_argument("--peer", help="IP of an idle host behind the switch, for the ageing test")
    ap.add_argument("--peers", type=int, default=3, help="idle hosts to try (default 3)")
    ap.add_argument("--age-wait", type=int, default=60, help="seconds to wait per host (default 60)")
    ap.add_argument("--loop-ports", type=lambda s: [int(x) for x in s.split(",")][:2])
    ap.add_argument("--psec-port", type=int)
    ap.add_argument("--qos-port", type=int)
    ap.add_argument("--walk-max", type=int, default=600)
    args = ap.parse_args(argv)
    checks = list(CHECKS) if "all" in args.checks else (["info"] + [c for c in args.checks if c != "info"])

    log = Log(time.strftime("hwcheck_%Y%m%d_%H%M%S.log"))
    log(f"hwcheck {args.host}: {' '.join(checks)}  ({time.strftime('%Y-%m-%d %H:%M:%S')})")
    password = args.password or (lambda: getpass.getpass(f"Password for {args.host}: "))
    sw = Switch(args.host, password)
    for name in checks:
        try:
            CHECKS[name](sw, log, args)
        except (OSError, fwupdate.Failure, ValueError, KeyError) as e:
            log.result(name, False, f"stopped: {e.__class__.__name__}: {e}")
    log("== summary")
    for name, word, detail in log.results:
        log(f"  {word:4} {name}")
    log(f"log: {os.path.abspath(log.path)}")
    return 1 if any(w == "FAIL" for _, w, _ in log.results) else 0


if __name__ == "__main__":
    sys.exit(main())
