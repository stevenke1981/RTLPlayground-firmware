# SNMP: read-only v1 and v2c agent

The SNMP agent answers SNMP v1 and v2c reads of the system group and of the
interface counters of the physical ports. It is off by default. `snmp on` opens
UDP port 161 on the switch. There is no SNMP v3, no traps and no SET.

**Security:** v1 and v2c send the community name in clear text. The default
community is `public`, which every SNMP scanner tries. Change it with
`snmp community` and use SNMP only on a trusted management network.

## Commands
```
snmp                                    show the state and the community
snmp on|off
snmp community <1-16 chars of A-Z a-z 0-9 _ . ->
```

Example:
```
snmp community lab_ro
snmp on
```

`snmp on` fails with an error when no UDP socket is free. A failed command is
not stored in the configuration.

## Supported objects
The prefix is 1.3.6.1.2.1 (MIB-II).

| OID | Object |
|-----|--------|
| 1.1.0 | sysDescr: `RTLPlayground <version> <machine name>` |
| 1.2.0 | sysObjectID: zeroDotZero |
| 1.3.0 | sysUpTime, in hundredths of a second |
| 1.4.0 | sysContact (empty) |
| 1.5.0 | sysName (the host name) |
| 1.6.0 | sysLocation (empty) |
| 2.1.0 | ifNumber |
| 2.2.1.<col>.<ifIndex> | ifTable, see below |

ifTable columns: 1 ifIndex, 2 ifDescr (`Port <n>` and the port name if one is
set), 3 ifType (6, ethernetCsmacd), 5 ifSpeed, 6 ifPhysAddress (the switch MAC),
8 ifOperStatus (1 up, 2 down), 10 ifInOctets, 11 ifInUcastPkts, 14 ifInErrors,
16 ifOutOctets, 17 ifOutUcastPkts and 20 ifOutErrors.

The ifIndex is the physical port number, 1 to 9. Only the ports that exist on
the board are listed. ifSpeed is 0 while a link is down, and it is capped at
`0xffffffff` for the speeds that do not fit a Gauge32 (the code marks 5G and 10G).

## Protocol behaviour
- GET and GETNEXT are answered.
- GETBULK (v2c only) is answered as GETNEXT: each variable binding gets one
  next object, and max-repetitions is ignored.
- SET is refused with an error reply: `noSuchName` in v1, `notWritable` in v2c.
- An unknown object gets `noSuchName` in v1. In v2c it gets `noSuchObject`, or
  `endOfMibView` for GETNEXT past the end of the table.
- Only version 0 (v1) and version 1 (v2c) are accepted. A request with another
  version, a wrong community or a malformed message gets no reply.
- A request is 20 to 480 bytes long. Every length inside it is checked against
  the datagram.
- A request has at most 16 variable bindings. A reply longer than 480 bytes is
  replaced by a `tooBig` error.
- There is one community, and it is 1 to 16 characters.

## Access
The agent does not check the VLAN. It answers on the interface the IP stack
receives UDP port 161 on, and which VLAN that is depends on the switch's
management path. The code does not limit SNMP to the management VLAN.

## Not yet verified on hardware
- The speed reported for 5G and 10G ports.
- Which VLANs reach the agent on a switch with several VLANs.
- Behaviour of `snmp on` after a reboot, with the line in the configuration.

Measured on an SR-S25G2206F running 9b92a3a, 2026-12-03:
- **Requests:** v1 and v2c GET answer.
- **Refusals:** a wrong community gets no reply, and SET returns notWritable (17).
- **Walk:** 79 objects in strictly increasing order, ending with endOfMibView.
- **Interfaces:** a 2.5G port reports ifSpeed 2500000000, and ifInOctets grows with the traffic.
- **Request size:** a GET with 18 varbinds returns tooBig.
## 變更歷史
| 日期 | 內容 |
|------|------|
| 2026-12-03 | 初版建立 |
