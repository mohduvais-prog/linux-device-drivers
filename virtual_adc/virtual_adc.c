// SPDX-License-Identifier: GPL-2.0-only
/* Educational virtual ADC: a semaphore limits concurrent conversions. */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/semaphore.h>
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/mutex.h>

#define ADC_CHANNELS 2
static struct semaphore conversion_slots;
static atomic_t conversion_sequence = ATOMIC_INIT(0);
static DEFINE_MUTEX(config_mutex);
static unsigned int delay_ms = 100;

static ssize_t adc_read(struct file *file, char __user *buf,
                        size_t count, loff_t *ppos)
{
    char line[96];
    unsigned int delay;
    int ret, seq, sample, len;

    if (!count)
        return 0;
    /* Semaphore allows up to two conversions at the same time. */
    ret = down_interruptible(&conversion_slots);
    if (ret)
        return ret;

    mutex_lock(&config_mutex);
    delay = delay_ms;
    mutex_unlock(&config_mutex);

    /* Represents a slow, sleeping ADC conversion, not real hardware. */
    msleep(delay);
    seq = atomic_inc_return(&conversion_sequence);
    sample = (seq * 37) % 1024;
    up(&conversion_slots);

    len = scnprintf(line, sizeof(line), "sample=%d sequence=%d\n", sample, seq);
    if (count < len)
        return -EINVAL;
    if (copy_to_user(buf, line, len))
        return -EFAULT;
    return len;
}

static ssize_t adc_write(struct file *file, const char __user *buf,
                         size_t count, loff_t *ppos)
{
    char line[24];
    unsigned int requested;
    int ret;

    if (!count || count >= sizeof(line))
        return -EINVAL;
    if (copy_from_user(line, buf, count))
        return -EFAULT;
    line[count] = '\0';
    ret = kstrtouint(line, 10, &requested);
    if (ret || requested < 1 || requested > 1000)
        return -EINVAL;
    mutex_lock(&config_mutex);
    delay_ms = requested;
    mutex_unlock(&config_mutex);
    return count;
}

static const struct file_operations adc_fops = {
    .owner = THIS_MODULE,
    .read = adc_read,
    .write = adc_write,
    .llseek = no_llseek,
};

static struct miscdevice adc_misc = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "virtual_adc_demo",
    .fops = &adc_fops,
    .mode = 0600,
};

static int __init adc_init(void)
{
    int ret;

    sema_init(&conversion_slots, ADC_CHANNELS);
    ret = misc_register(&adc_misc);
    if (!ret)
        pr_info("virtual_adc_demo: ready, 2 concurrent slots\n");
    return ret;
}

static void __exit adc_exit(void)
{
    misc_deregister(&adc_misc);
    pr_info("virtual_adc_demo: unloaded\n");
}

module_init(adc_init);
module_exit(adc_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Educational virtual ADC character driver with counting semaphore and mutex");
