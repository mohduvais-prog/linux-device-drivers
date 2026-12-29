# GPIO interrupt character driver: synchronization example

This is an **educational Linux GPIO consumer character driver** demonstrating a hard interrupt handler, a spinlock, a mutex, an atomic counter, a wait queue and `poll()`.

It uses two real GPIOs on a development board: one input that can generate interrupts, and one output. It is not a GPIO-controller driver. **Do not use it on production hardware without review and testing.**

## Files

- `gpio_irq_char_commented.c`: the driver source (rename to `gpio_irq_char.c` when using the Makefile below)
- `Makefile`: external kernel module build
- `gpio_monitor.py`: optional user-space monitor (example below)

## What happens in the driver?

| Context | Operation | Synchronization |
|---|---|---|
| Hard IRQ handler | Reads input GPIO and stores the latest state | `spin_lock_irqsave()` / `spin_unlock_irqrestore()` |
| Hard IRQ handler | Counts interrupt events | `atomic_inc()` |
| Process-context `read()` | Waits for an edge, then snapshots the input state | Wait queue and spinlock |
| Process-context `write()` | Sets output GPIO to 0 or 1 | `mutex_lock()` / `mutex_unlock()` |
| Process-context `poll()` | Reports whether a new edge is available | Wait queue and atomic event count |

A mutex or sleeping semaphore must **not** be acquired in the hard IRQ handler. The input GPIO must be non-sleeping because the handler uses `gpio_get_value()`.

## Requirements

- A Linux development board with a GPIO input capable of generating an IRQ and a separate unused output GPIO.
- The correct **global Linux GPIO numbers**. These are not physical header-pin numbers. The example uses the legacy global GPIO API for simplicity; modern production drivers should use GPIO descriptors and platform/device-tree integration.
- Appropriate pin multiplexing, input pull-up/pull-down and electrical voltage levels.
- For an LED, use an appropriate resistor/driver. Do not connect outputs directly to supply rails or to each other.
- Root access, kernel headers/build tree matching the running kernel, and a kernel with modules, misc devices and GPIO support.

## Build

Save the driver as `gpio_irq_char.c` beside this Makefile:

```make
obj-m += gpio_irq_char.o
KDIR ?= /lib/modules/$(shell uname -r)/build
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
```

Run:

```bash
make
```

## Load

Substitute **actual numbers from your board**, not the text placeholders:

```bash
sudo insmod gpio_irq_char.ko input_gpio=INPUT_NUMBER output_gpio=OUTPUT_NUMBER
ls -l /dev/gpio_irq_demo
sudo dmesg | tail -n 20
```

`misc_register()` registers the character device. With devtmpfs/udev, the node normally appears as `/dev/gpio_irq_demo`. The module requests rising and falling IRQ edges; the selected controller must support the requested trigger type.

## Write to the output GPIO

```bash
printf '1\n' | sudo tee /dev/gpio_irq_demo
printf '0\n' | sudo tee /dev/gpio_irq_demo
```

`write()` accepts only `0` or `1`, optionally followed by a newline. It protects the potentially sleeping output operation using a mutex.

## Read input events

The device's `read()` blocks until an input edge occurs. For a simple monitor, save this as `gpio_monitor.py`:

```python
import os
import select

fd = os.open('/dev/gpio_irq_demo', os.O_RDONLY | os.O_NONBLOCK)
poller = select.poll()
poller.register(fd, select.POLLIN)
try:
    while True:
        for _, flags in poller.poll():
            if flags & select.POLLIN:
                try:
                    print(os.read(fd, 128).decode().strip())
                except BlockingIOError:
                    pass
            if flags & (select.POLLERR | select.POLLHUP):
                raise RuntimeError('Device error')
except KeyboardInterrupt:
    pass
finally:
    os.close(fd)
```

Run as root, then toggle the input safely:

```bash
sudo python3 gpio_monitor.py
```

Illustrative output:

```text
events=1 input=1 output=0
events=2 input=0 output=1
```

The event count is cumulative. Multiple edges can be coalesced into one notification; this driver does **not** implement a lossless event queue or debounce. Each open file descriptor tracks its own last-seen count.

## Unload

Stop the monitor and close any open descriptors before unloading:

```bash
sudo rmmod gpio_irq_char
```

## Limitations and validation

- This driver is intended for **non-PREEMPT_RT** teaching examples using a hard IRQ and a non-sleeping GPIO controller. PREEMPT_RT changes locking and interrupt semantics; validate separately before using it there.
- It does not provide debounce, timestamps, an event FIFO, power management or hot-unplug handling.
- It uses legacy global GPIO numbering and is not portable to every board without adapting GPIO acquisition.
- The source has **not been compiled against a matching kernel build tree or tested on hardware** in the generation environment. Run `make W=1` and test on a disposable development board before publishing it as validated code.

## References

- [GPIO consumer API](https://docs.kernel.org/driver-api/gpio/consumer.html)
- [Generic IRQ handling](https://docs.kernel.org/core-api/genericirq.html)
- [Miscellaneous devices](https://docs.kernel.org/driver-api/misc_devices.html)
- [Kernel locking rules](https://docs.kernel.org/locking/locktypes.html)
- [Building external modules](https://docs.kernel.org/kbuild/modules.html)
