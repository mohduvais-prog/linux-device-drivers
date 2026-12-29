# Design notes: why two drivers?

A real GPIO interrupt handler is an **atomic context**. It cannot call a sleeping mutex or a blocking semaphore acquisition. In contrast, an ADC conversion often needs to wait for hardware or a bus transaction and is naturally a process-context operation.

Trying to demonstrate all four synchronization mechanisms inside a single interrupt handler would teach the wrong lesson. Therefore the examples are split:

1. **GPIO character driver:** hard IRQ + process context, spinlock for IRQ-shared state, atomic event counter, mutex for potentially sleeping output GPIO operations.
2. **Virtual ADC character driver:** process-context readers, counting semaphore for two concurrent conversions, mutex for delay configuration, atomic sequence number.

The GPIO example uses `spin_lock_irqsave()` in both the IRQ and process-side snapshot paths. The hard IRQ handler only uses operations that are safe in that context, including a non-sleeping GPIO read. The output path uses `gpio_set_value_cansleep()` under a mutex in process context. A semaphore would be inappropriate in the hard IRQ handler.

The virtual ADC models **two independent conversion slots**, not a single shared ADC register. A real single ADC conversion engine should normally serialize access with one lock or hardware queue. The two-slot design is deliberate so readers can observe the semaphore's counting behavior.

## Hardware portability

The GPIO example uses `gpio_request()` and global GPIO numbers because this makes the code short enough for a learning exercise. These APIs are legacy. Production Linux drivers should normally use `gpiod_get()`/`devm_gpiod_get()` with platform/DT or ACPI description. GPIO controllers that can sleep require a threaded IRQ and `gpiod_get_value_cansleep()` in the threaded handler, not a hard IRQ handler.

## Things not demonstrated

- Hardware IRQ acknowledgement and debounce policies (controller-specific).
- Hot unplug, runtime PM, suspend/resume and safe platform unbind.
- IRQ-sharing (`IRQF_SHARED`) or nested IRQ chips.
- DMA and IIO ADC integration.
- PREEMPT_RT validation: lock semantics differ and must be reviewed for the target kernel.
- Benchmarking and performance comparison.

## Code review checklist for a real target

- Confirm GPIO numbers and pin mux, electrical levels, and controller capabilities.
- Verify IRQ edge polarity, debounce, and pull configuration.
- Ensure `gpio_cansleep(input_gpio)` is false for the hard IRQ path.
- Build against matching headers, run `make W=1`, and review warnings.
- Test multiple simultaneous readers and writers.
- Test signal interruption of blocked `read()` and `down_interruptible()`.
- Confirm `rmmod` behavior while user-space descriptors are open.
- Test on the intended kernel and hardware, not only in a VM.
