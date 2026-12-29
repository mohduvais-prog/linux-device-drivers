// SPDX-License-Identifier: GPL-2.0-only
/*
 * Educational virtual ADC character driver (no physical ADC hardware).
 *
 * User space reads one synthetic ADC sample per open() of the device.
 * No write() operation is provided: an ADC is an input device here.
 *
 * Demonstrates a counting semaphore across concurrent process-context
 * read() calls, and an atomic counter for completed conversions.
 */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/semaphore.h>
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/kernel.h>

#define ADC_SLOTS 2
#define ADC_LINE_MAX 64
#define MIN_DELAY_MS 1U
#define MAX_DELAY_MS 1000U

/* Read-only module parameter. Set at insmod time, not via device write(). */
static unsigned int delay_ms = 100;
module_param(delay_ms, uint, 0444);
MODULE_PARM_DESC(delay_ms, "Simulated conversion time, 1..1000 ms");

/* Two independent simulated ADC conversion slots. A third reader waits. */
static struct semaphore conversion_slots;

/* Atomic sequence number, incremented after every completed conversion. */
static atomic_t completed = ATOMIC_INIT(0);

/*
 * Each newly opened descriptor can return one sample. After the first
 * successful read, *ppos is nonzero, so the next read returns EOF (0).
 * This makes normal tools such as cat work without looping forever.
 *
 * read() runs in process context. It may sleep, unlike a hard IRQ handler.
 */
static ssize_t virtual_adc_read(struct file *file, char __user *user_buf,
                                size_t count, loff_t *ppos)
{
    char line[ADC_LINE_MAX];
    int ret, seq, len;
    unsigned int sample;

    if (*ppos != 0)
        return 0;
    if (count == 0)
        return 0;
    /* Avoid starting a conversion if the caller's buffer is too small. */
    if (count < ADC_LINE_MAX)
        return -EINVAL;

    /* P/acquire: sleep interruptibly if both slots are in use. */
    ret = down_interruptible(&conversion_slots);
    if (ret)
        return ret; /* No permit acquired: do not release one. */

    /* A real driver would start a conversion and wait for completion here.
     * This educational driver simply simulates the conversion delay.
     */
    msleep(delay_ms);

    /* Increment the sequence without needing a separate lock. */
    seq = atomic_inc_return(&completed);
    /* Deterministic synthetic 10-bit sample; no actual voltage measured. */
    sample = (((unsigned int)seq % 1024U) * 37U) % 1024U;

    /* V/release: another waiting read() can now start its conversion. */
    up(&conversion_slots);

    len = scnprintf(line, sizeof(line),
                    "sample=%u sequence=%d\n", sample, seq);
    if (copy_to_user(user_buf, line, len))
        return -EFAULT;
    *ppos += len;
    return len;
}

/* Read-only character device: deliberately no .write callback. */
static const struct file_operations virtual_adc_fops = {
    .owner = THIS_MODULE,
    .read = virtual_adc_read,
    .llseek = no_llseek,
};

/* misc_register() registers the device and its file operations. */
static struct miscdevice virtual_adc_misc = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "virtual_adc_demo",
    .fops = &virtual_adc_fops,
    .mode = 0400,
};

static int __init virtual_adc_init(void)
{
    int ret;

    if (delay_ms < MIN_DELAY_MS || delay_ms > MAX_DELAY_MS)
        return -EINVAL;

    sema_init(&conversion_slots, ADC_SLOTS);
    atomic_set(&completed, 0);

    /* With devtmpfs/udev, /dev/virtual_adc_demo normally appears here. */
    ret = misc_register(&virtual_adc_misc);
    if (ret)
        return ret;
    pr_info("virtual_adc_demo: loaded, slots=%d delay=%u ms\n",
            ADC_SLOTS, delay_ms);
    return 0;
}

static void __exit virtual_adc_exit(void)
{
    misc_deregister(&virtual_adc_misc);
    pr_info("virtual_adc_demo: unloaded\n");
}

module_init(virtual_adc_init);
module_exit(virtual_adc_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only virtual ADC: counting semaphore and atomic sequence");
