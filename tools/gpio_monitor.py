#!/usr/bin/env python3
"""Wait for GPIO edge events from /dev/gpio_irq_demo (Ctrl+C to stop)."""
import os
import select

PATH = '/dev/gpio_irq_demo'
fd = os.open(PATH, os.O_RDONLY | os.O_NONBLOCK)
try:
    poller = select.poll()
    poller.register(fd, select.POLLIN)
    print('Waiting for GPIO edges; press Ctrl+C to stop...', flush=True)
    while True:
        for _, flags in poller.poll(1000):
            if flags & (select.POLLERR | select.POLLHUP):
                raise RuntimeError('GPIO device reported error')
            if flags & select.POLLIN:
                try:
                    print(os.read(fd, 128).decode().strip(), flush=True)
                except BlockingIOError:
                    pass
except KeyboardInterrupt:
    pass
finally:
    os.close(fd)
