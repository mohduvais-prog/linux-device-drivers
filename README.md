# Linux kernel synchronization in practical character drivers

These are **two educational character drivers**, designed to accompany the article on Linux kernel race conditions. Unlike a shared-counter-only demonstration, they have actual `read()`, `write()`, interrupt and concurrency paths.

- `gpio_irq_char/`: **real GPIO** input interrupt and output character driver. Requires a supported Linux board and two **unreserved** GPIOs. Uses `request_irq()` with a hard IRQ handler, spinlock, atomic counter, mutex, wait queue and `poll()`.
- `virtual_adc/`: **software-only ADC-like** character driver. No physical ADC required. Uses a counting semaphore to limit two concurrent conversions, mutex for shared configuration and an atomic sequence number.

These are teaching examples, **not production drivers**. In particular, the GPIO example uses legacy **global GPIO numbers** to keep the lab setup short. Modern production drivers should normally use GPIO descriptors and platform/device-tree integration. Do not connect GPIOs to voltages outside your board's limits.

## Synchronization map

| Mechanism | Where used | Why |
|---|---|---|
| Spinlock (`spin_lock_irqsave`) | GPIO hard IRQ handler and process-context `read()` | Protects the last observed input value across interrupt and process contexts. No sleeping inside the lock. |
| Atomic (`atomic_inc`, `atomic_read`) | GPIO IRQ count; ADC conversion sequence | Updates a simple counter without a separate application lock. |
| Mutex (`mutex_lock`) | GPIO `write()`; ADC configuration | Serializes operations in process context that may sleep. |
| Counting semaphore (`down_interruptible`, `up`) | ADC `read()` | Allows up to two simultaneous conversions, making other readers wait. |

## Requirements

- Linux kernel with `CONFIG_MODULES`, `CONFIG_MISC_DEVICES` and `CONFIG_GPIOLIB` for GPIO.
- Kernel headers/build tree matching the running kernel, GCC/Clang and make.
- Root permissions to load modules. Secure Boot/module-signing restrictions may apply.
- For GPIO: a board with a non-sleeping input GPIO that can generate an IRQ, plus an output GPIO. Replace `INPUT_GLOBAL_NUMBER` and `OUTPUT_GLOBAL_NUMBER` with numeric values. The numbers are **global Linux GPIO numbers**, not physical header pin numbers or BCM identifiers.
- For ADC: no physical hardware needed.

On Debian/Ubuntu with distribution kernel headers:

```bash
sudo apt install build-essential linux-headers-$(uname -r)
```

## Build

```bash
make -C gpio_irq_char
make -C virtual_adc
```

For a different kernel build tree:

```bash
make -C gpio_irq_char KDIR=/path/to/kernel/build
make -C virtual_adc KDIR=/path/to/kernel/build
```

## 1. GPIO character driver

**Wiring:** Connect an input GPIO to a debounced button or safe logic source, with an appropriate pull-up/pull-down as required by your board. Connect a separate output GPIO to an LED **through an appropriate current-limiting resistor or driver**. Confirm the GPIOs are free and use correct voltage levels. Do not short output pins together.

Load with actual GPIO numbers for your board (the following placeholders are **not real pin assignments**):

```bash
sudo insmod gpio_irq_char/gpio_irq_char.ko input_gpio=INPUT_GLOBAL_NUMBER output_gpio=OUTPUT_GLOBAL_NUMBER
ls -l /dev/gpio_irq_demo
sudo python3 tools/gpio_monitor.py
```

In another terminal, toggle the output:

```bash
printf '1\n' | sudo tee /dev/gpio_irq_demo
printf '0\n' | sudo tee /dev/gpio_irq_demo
```

Trigger an edge on the input GPIO. The monitor should print lines similar to:

```text
events=1 input=1 output=0
events=2 input=0 output=1
```

These are **illustrative**, not measured outputs. `read()` waits for an edge (or returns `EAGAIN` for non-blocking access), and `poll()` reports when a new event is available. Each open file descriptor keeps its own last-seen event count. Edges can be coalesced; this is **not** a lossless event queue. The counter can wrap eventually.

Stop the monitor before unloading:

```bash
sudo rmmod gpio_irq_char
```

### How synchronization works in the GPIO driver

1. A hardware edge invokes `gpio_demo_irq()` in **hard interrupt context**.
2. The ISR reads a **non-sleeping GPIO**, takes a spinlock to update `last_input`, increments an atomic event count, and wakes waiting readers.
3. `read()` runs in **process context**, waits for a new event, takes the same spinlock to snapshot input state, and uses the mutex to read the output state.
4. `write()` runs in process context and uses a mutex around `gpio_set_value_cansleep()`. It must **not** hold a spinlock across this operation.
5. `poll()` lets a user-space process wait efficiently for the next event.

**Limitations:** Legacy global GPIO numbers are not stable across boards and kernels; not every GPIO can generate an IRQ. This driver requests both rising and falling edge triggers and may fail on controllers that do not support both. It is not a GPIO-controller driver; it is a simple GPIO **consumer** exposed through a character device. There is no debounce, event timestamping or FIFO. A real product should use descriptor-based GPIO acquisition and a device-tree/platform driver. The input GPIO must be non-sleeping for this hard IRQ handler.

## 2. Virtual ADC character driver

Load and test:

```bash
sudo insmod virtual_adc/virtual_adc.ko
ls -l /dev/virtual_adc_demo
sudo python3 tools/adc_parallel.py
```

Change simulated conversion delay (1-1000 ms):

```bash
printf '200\n' | sudo tee /dev/virtual_adc_demo
sudo python3 tools/adc_parallel.py
```

Unloading:

```bash
sudo rmmod virtual_adc
```

### How synchronization works in the ADC driver

1. Six user threads may call `read()` simultaneously.
2. The semaphore starts with **2 permits**. Only two calls may enter the simulated conversion at once; the rest wait in `down_interruptible()`.
3. The conversion sleeps for the configured delay using `msleep()` to represent a slow ADC operation.
4. The atomic counter generates a unique sequence number for each completed conversion.
5. `up()` releases a permit, allowing another waiting reader to continue.
6. `write()` changes the delay under a mutex. A conversion takes a snapshot of that configuration before sleeping.

The sample value is **synthetic** (`sequence * 37 % 1024`), not a voltage reading or a real ADC measurement. The module does not implement Linux IIO; a production ADC driver would normally use the IIO subsystem.

## Debugging

- **KCSAN:** `CONFIG_KCSAN=y` on a test kernel. It can detect unsynchronized memory accesses; the provided code is intended to be correctly synchronized, so **no report is expected**. See `docs/debugging.md`.
- **Lockdep:** `CONFIG_PROVE_LOCKING=y`. The kernel can report invalid lock dependencies during exercised paths. No warning is expected in normal use.
- **Ftrace:** `CONFIG_FTRACE=y`, and `CONFIG_FUNCTION_TRACER=y` for function tracing. See `docs/debugging.md`.

## Files

```text
linux_kernel_driver_examples/
  gpio_irq_char/gpio_irq_char.c
  gpio_irq_char/Makefile
  virtual_adc/virtual_adc.c
  virtual_adc/Makefile
  tools/gpio_monitor.py
  tools/adc_parallel.py
  docs/debugging.md
  docs/design-notes.md
  README.md
  LICENSE
  .gitignore
```

## Important safety and validation note

The code was checked for basic structure, but **not compiled against a real kernel build tree or run on hardware in this environment**. Before calling it a tested reference, compile it against your target kernel, check compiler warnings, and run the tests on a development board. Kernel GPIO and interrupt behavior varies across platforms. Do not use these examples in a safety-critical or production system without a full driver review.

## References

- [Linux GPIO consumer interface](https://docs.kernel.org/driver-api/gpio/consumer.html)
- [Generic IRQ handling](https://docs.kernel.org/core-api/genericirq.html)
- [Miscellaneous character devices](https://docs.kernel.org/driver-api/misc_devices.html)
- [Lock types and PREEMPT_RT](https://docs.kernel.org/locking/locktypes.html)
- [Building external modules](https://docs.kernel.org/kbuild/modules.html)
