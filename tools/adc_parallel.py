#!/usr/bin/env python3
"""Read the virtual ADC concurrently, measuring semaphore-limited latency."""
import concurrent.futures
import os
import time

PATH = '/dev/virtual_adc_demo'

def read_one(index):
    start = time.monotonic()
    fd = os.open(PATH, os.O_RDONLY)
    try:
        data = os.read(fd, 128).decode().strip()
    finally:
        os.close(fd)
    return index, data, time.monotonic() - start

with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
    for index, data, elapsed in pool.map(read_one, range(6)):
        print(f'reader={index} {data} elapsed={elapsed:.3f}s')
