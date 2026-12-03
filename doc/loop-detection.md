# Loop detection

Loop detection looks for a switching loop with the switch's own probe frames
and blocks the port on which a loop is found. It is off by default. While
spanning tree runs, loop detection does nothing and releases its blocks, so
use one or the other: loop detection is meant for networks without STP.

## Commands
```
loopdet                          show the state
loopdet on|off
loopdet interval <1-60>          seconds between probes (default 5)
loopdet recover <0|10-3600>      seconds before a blocked port is released (default 60, 0 = keep it blocked)
loopdet clear                    release every blocked port now
```

Example:
```
loopdet interval 10
loopdet recover 120
loopdet on
```

A command that is stored successfully is kept in the configuration like the
other commands, so `loopdet on` is restored after a reboot.

## How it works
1. Every `interval` seconds the switch sends a probe from each linked port that
   is not blocked. A probe is a broadcast Ethernet frame with EtherType `0x9000`.
   Its payload carries the letters `RLD`, the port it left and a nonce that is
   taken when `loopdet on` runs.
2. A probe that comes back to the switch with the same nonce shows that the port
   it arrived on and the port it left are connected in a loop. The arrival port
   is blocked: its spanning-tree state is set to discarding, and the switch logs
   `LOOP: port <n> blocked, probe from port <m>`. A probe is ignored when either
   of its two ports is already blocked.
3. A blocked port is released when the recover time runs out, when its link goes
   down, on `loopdet clear`, or on `loopdet off`. With recover set to 0 it stays
   blocked until one of the other three happens.

## Status
- Web UI: the Spanning tree tab has a Loop detection card with the state of
  each port, the number of detections and the time left until a blocked port is
  released.
- `GET /loop.json` gives the same data, see [api.md](api.md).

## Not yet verified on hardware
- A loop through other switches, and probes that cross a VLAN-tagged path.
- Behaviour with more than one loop at once.
- Only the arrival port is blocked. The other end of the loop is not blocked
  directly.

Measured on an SR-S25G2206F running 9b92a3a, 2026-12-04, with one cable
between ports 2 and 3. Settings were `loopdet interval 2` and `loopdet recover 0`,
with broadcast and multicast storm control at 100 pps on ports 2 and 3 as a
safety net:
- **Probe delivery:** the probes reach the CPU (`loop_in()` works).
- **Detection:** after `stp off`, port 3 was blocked within 2.3 s and 1.8 s in
  two runs.
- **Holding:** while port 3 stayed blocked for 10 s, ports 2 and 3 each
  counted about 5 packets. The management page answered in 38-68 ms the whole
  time.
- **STP alone:** with STP on, RSTP blocked port 3 itself (backup role).
## 變更歷史
| 日期 | 內容 |
|------|------|
| 2026-12-03 | 初版建立 |
