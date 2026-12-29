# Debugging these driver examples

These examples are intended to use valid synchronization. **KCSAN and Lockdep should not be expected to report a bug during a normal run.** To demonstrate an actual sanitizer warning, create a separate intentionally unsafe test module in a disposable VM; do not introduce deliberate races into the GPIO driver connected to hardware.

| Tool | Setup | How to use | Where to look |
|---|---|---|---|
| KCSAN | Boot test kernel with `CONFIG_KCSAN=y` | Exercise the same shared data concurrently. Sampling means detection is not guaranteed. | `sudo dmesg | grep -i -A 20 KCSAN` |
| Lockdep | Boot test kernel with `CONFIG_PROVE_LOCKING=y` | Exercise locking paths. Potential lock-order bugs can be reported before an actual deadlock. | `sudo dmesg | grep -Ei 'lockdep|circular locking|inconsistent lock'` |
| Ftrace | `CONFIG_FTRACE=y` and `CONFIG_FUNCTION_TRACER=y` | Trace GPIO ISR or ADC read path if symbols are traceable. | `/sys/kernel/tracing/trace` |
| Kernel logs | `CONFIG_PRINTK=y` | Load/unload drivers, inspect messages. | `sudo dmesg -w` |

## Ftrace example

On a test kernel with tracefs mounted, as root:

```bash
cd /sys/kernel/tracing
echo 0 > tracing_on
echo nop > current_tracer
echo > trace
# If this function is available in available_filter_functions:
grep gpio_demo_irq available_filter_functions
# Optionally: echo gpio_demo_irq > set_ftrace_filter
echo function > current_tracer
echo 1 > tracing_on
# Trigger GPIO input edges from another terminal.
cat trace
echo 0 > tracing_on
echo nop > current_tracer
```

Use `cat trace_pipe` instead of `cat trace` to stream live events. The trace directory may need mounting with `mount -t tracefs nodev /sys/kernel/tracing`.

**Caution:** Ftrace observes execution; it is not a race detector. KCSAN detects data races; Lockdep checks locking dependencies. Their availability depends on the kernel configuration.
