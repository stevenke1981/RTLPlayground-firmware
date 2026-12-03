# Port security: MAC limit per port

Port security limits the number of MAC addresses the switch learns on a port.
It is off by default: the boot value of each port's limit (`0x1040`, 4160) means
no user limit.

## Commands
```
psec                          show the action register and each port's limit and count
psec <port> <1-4096>          learned-address limit of a port
psec <port> off               remove the limit
```

Example:
```
psec 2 8
```
Port 2 may then learn eight addresses. The port is the physical port number, as
on the front panel.

## What happens
- Setting a limit writes the port's learn-limit register and removes the port's
  learned (dynamic) entries, so the count starts again from zero.
- Once a second the firmware checks the ports with a limit. A port whose count
  reaches its limit logs `PSEC: port <n> reached its limit of <m> addresses`
  once. It logs again only after its count has fallen below the limit.
- `psec off` writes the boot value back, so the port has no limit.

## Action at the limit: not yet known
The chip has an action setting (bits 1:0 of register `0x4f80`) that decides what
happens to frames from new addresses once a port is at its limit. The firmware
reads it and shows it in `psec` and in `/l2cfg.json`, but it has no command to
change it, because its meaning has not been measured on the switch. Frames from
further addresses may be dropped.

## Do not limit the management port
Once the limit of a port is reached, the traffic of a new address on that port
may be dropped. If the port carries your management connection (web or SNMP),
the switch can become unreachable from it. Do not set a limit on that port.

## Web UI
The L2 tab has a per-port address limit with the learned count and a full badge.
The state is in `GET /l2cfg.json`, see [api.md](api.md).

## Not yet verified on hardware
- The action at the limit (see above).
- Whether the count is reset as expected after `psec <port> off` and after a
  reboot.
## 變更歷史
| 日期 | 內容 |
|------|------|
| 2026-12-03 | 初版建立 |
