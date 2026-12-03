# Internal RAM and the stack

The internal RAM (see [hardware.md](hardware.md)) holds the register banks,
the bit variables, `DSEG`, the overlay segment and the stack. All but the
stack have to sit below `0x80`, where direct addressing reaches. The stack
starts behind the last of them and grows up to `0xff`.

The linker writes the result to `output/<machine>/rtlplayground.mem`:

```
16 bit mode initial stack starts at: 0x74 (sp set to 0x73) with 140 bytes available.
```

`make bank_size` and the CI job summary print both sides of this next to
main: `direct RAM free` is what is left below `0x80`, `stack available` is
the room for the stack.

When the direct RAM is used up, the build fails at link time with
`Could not get N consecutive bytes in internal RAM`. The stack then still
has the 128 bytes above `0x80`.

Nothing reports a stack that grows past `0xff`: the stack pointer wraps
into the register banks. How deep the stack went on a running switch is
shown by `health`, see [health.md](health.md).

## Local variables

SDCC keeps an automatic variable in registers, also when it is declared
`__xdata`. A value that has to survive a call is saved in a spill slot
(`sloc`) in `DSEG`, so it costs direct RAM and with that stack.

- Use `static __xdata` for the locals of a function that is not re-entered.
  A static is not kept in registers.
- Use `volatile __xdata` where a static would have the wrong lifetime. It
  costs more code than the static.
- `--opt-code-size` and `--max-allocs-per-node` do not change where the
  spill slots go.

`grep sloc output/<machine>/<file>.asm` shows the slots of a file.

## Keeping the stack

The Sirivision build in CI fails when fewer than 140 bytes are left for the
stack (`tools/bank_lint.py --stack-min 140`), and it keeps the generated
`.asm` files, also when the link itself fails. Lessons from the last changes:

- SDCC keeps the parameters after the first, and the locals that have to
  survive a call, of a non-reentrant function in `DSEG`, which is direct RAM.
  Declare them `__xdata`, or `static __xdata` for a local, to keep them out
  of direct RAM.
- A boolean result that is kept across a call uses a bit spill slot (`BSEG`).
  A plain `uint8_t` with an early branch avoids it.
- `UIP_CONF_STATISTICS 0` cost 8 bytes of `DSEG`: `uip_process()` then gets
  four more spill slots. The statistics stay at 1 in `uip/uip-conf.h`.
- To see the spill slots of a failed build, use
  `grep -A20 '.area DSEG' <file>.asm` on the `.asm` file of the module.

## 變更歷史
| 日期 | 內容 | 影響範圍 |
|------|------|----------|
| 2026-12-03 | 新增「Keeping the stack」；範例堆疊剩餘量由 143 改為 140 bytes | doc/internal-ram.md |
