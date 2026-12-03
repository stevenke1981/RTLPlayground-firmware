# QoS: priority and queue mapping

The QoS commands choose the priority the switch gives a frame and the queue
that priority is sent to. It is off by default: no register is written until a
`qos` command runs.

## Commands
```
qos                                 show the registers (raw words)
qos trust hw|port|1p|dscp           where the priority of a frame comes from
qos pri <port> <0-7>                default priority of a port
qos 1p <8 digits 0-7>               802.1p (PCP) 0..7 to priority
qos dscp <8 digits 0-7>             DSCP class 0..7 to priority
qos queue <8 digits 0-7>            priority 0..7 to queue, on every port
```

Examples:
```
qos trust 1p
qos pri 3 5
qos 1p 01122334
qos queue 00112233
```

- The port in `qos pri` is the physical port number, as on the front panel.
- In the three 8-digit words the first digit is for the first value: PCP 0,
  DSCP class 0 (code points 0-7) or priority 0. The digit is the result.
  `qos 1p 01122334` maps PCP 0 to 0, PCP 1 to 1, PCP 2 to 1, PCP 3 to 2 and so on.
- `qos dscp` has one digit per class of eight code points. DSCP 46 (EF) is in
  class 5 (code points 40-47), so the fifth digit gives its priority.
- `qos queue` has no port argument. The queue map is written to every port.
  Each port's queue map can be read in `qos` and `GET /qos.json`, but not set
  separately.
- A command with a bad argument changes nothing. `qos` without arguments shows
  the registers.

## Trust modes
- `hw`: the chip's own weight setting. The first `qos trust` change saves the
  word read at that time, and `qos trust hw` restores it.
- `port`: the default priority of the port (`qos pri`).
- `1p`: the 802.1p priority tag, mapped with `qos 1p`.
- `dscp`: the IP DSCP, mapped with `qos dscp`.

The mode selects one of three weight words in register `0x5198` (bits 24:0;
the other bits are kept): `0x0811201` for port, `0x0811030` for 802.1p and
`0x0814024` for DSCP.

`qos pri` writes the port default priority into both `PORT_PRI` and
`PORT_PRI_DUP` (`0x5170`, and its duplicate), so both registers are changed.

## Web UI
The QoS tab holds the trust mode, the port default priorities, the 802.1p and
DSCP maps and the queue map. Only the values that changed are sent as commands.
The raw register words are at `GET /qos.json`, see [api.md](api.md).

## Not yet verified on hardware
- The effect on the wire: which queue is served first, and whether the
  priorities change the forwarding order under load.
- The weight words are taken from the register notes, not from a measurement.

Measured on an SR-S25G2206F running 9b92a3a, 2026-12-03:
- **Power-on values:**
  - zero: PRI_WEIGHT, PORT_WEIGHT_SEL, PORT_PRI, PORT_PRI_DUP and the DSCP map
  - 0x76543210 (identity): the 802.1p map, QID_TO_PRI and every queue map
- **Read-back:** after `qos pri 2 5`, both PORT_PRI and PORT_PRI_DUP read
  0x00028000 (logical port 5). The `qos 1p` map also reads back as written.
## 變更歷史
| 日期 | 內容 |
|------|------|
| 2026-12-03 | 初版建立 |
