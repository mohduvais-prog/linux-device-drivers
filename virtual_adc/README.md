# Virtual ADC (read-only character-driver example)

This educational Linux kernel module simulates an ADC. It does not access hardware and is not an IIO driver.

## Interface

- `/dev/virtual_adc_demo`: **read-only** character device. Each open returns one synthetic sample; the next read on the same open descriptor returns EOF.
- There is **no `.write` callback**. The driver does not generate analog output.
- `delay_ms`: read-only module parameter, set at module insertion (1 to 1000 milliseconds).
- A counting semaphore starts with two permits, allowing two simultaneous simulated conversions. More concurrent readers wait.
- `atomic_inc_return()` gives each completed conversion a sequence number.

For real ADC hardware, use the Linux Industrial I/O (IIO) subsystem. The IIO interface commonly provides sysfs raw channel readings and buffered data through `/dev/iio:deviceX`.

## Build

Place `virtual_adc_readonly.c` and the following `Makefile` together:

```make
obj-m += virtual_adc_readonly.o
KDIR ?= /lib/modules/$(shell uname -r)/build
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
```

Run `make` against a matching kernel build tree.

## Test

On a disposable development VM:

```bash
sudo insmod virtual_adc_readonly.ko delay_ms=200
sudo cat /dev/virtual_adc_demo
sudo rmmod virtual_adc_readonly
```

Example output (illustrative only):

```text
sample=37 sequence=1
```

To demonstrate the semaphore, start 4 or more concurrent readers, each opening `/dev/virtual_adc_demo` separately. With two slots and a 200 ms conversion delay, two can convert concurrently while others wait. Actual scheduling and timing vary.

## Technical notes

- The conversion delay is simulated using `msleep()` in process context, never in hard IRQ context.
- `down_interruptible()` may return early if a signal interrupts the wait; `up()` is called only after successful acquisition.
- The atomic counter protects the completion sequence, not the semaphore permits.
- `*ppos` provides EOF after one sample per open. This makes `cat` terminate.
- The minimum user read buffer is 64 bytes for simplicity; smaller buffers return `-EINVAL` without starting a conversion.
- No mutex is needed in this revised ADC example because the delay is fixed after module load. Mutex usage is already demonstrated by the companion GPIO character driver in its process-context output path.
- The code has not been compiled or executed against a real target kernel in this environment. Verify build and runtime behavior before presenting it as tested.

References:
- https://docs.kernel.org/iio/iio_devbuf.html
- https://docs.kernel.org/driver-api/misc_devices.html
- https://docs.kernel.org/locking/locktypes.html
