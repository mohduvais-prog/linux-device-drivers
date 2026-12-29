// SPDX-License-Identifier: GPL-2.0-only
/* Educational GPIO character driver. Global GPIO numbers are legacy;
 * production drivers should use descriptor-based GPIO APIs and device tree.
 */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/gpio.h>
#include <linux/interrupt.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/atomic.h>
#include <linux/wait.h>
#include <linux/poll.h>

/* Select two unused GPIOs on the development board. These are Linux global
 * GPIO numbers, not connector pin numbers. The input must support an IRQ.
 */
static int input_gpio = -1;
module_param(input_gpio, int, 0444);
MODULE_PARM_DESC(input_gpio, "Input GPIO global number");
static int output_gpio = -1;
module_param(output_gpio, int, 0444);
MODULE_PARM_DESC(output_gpio, "Output GPIO global number");

/* Mutex: protects output operations, which may sleep on some GPIO chips.
 * Never acquire this mutex in the hard interrupt handler.
 */
static DEFINE_MUTEX(output_mutex);
/* Spinlock: protects input state shared by hard IRQ and process context. */
static DEFINE_SPINLOCK(irq_state_lock);
/* Atomic: count interrupt events without a separate counter lock. */
static atomic_t irq_events = ATOMIC_INIT(0);
/* Readers sleep here until the IRQ handler announces another event. */
static DECLARE_WAIT_QUEUE_HEAD(event_wait);
static int last_input, output_value, irq_number;

/* Every open descriptor has its own last-observed interrupt count. */
struct gpio_reader { unsigned int seen; };

/* HARD IRQ CONTEXT: do not sleep, allocate GFP_KERNEL memory or use mutexes.
 * gpio_get_value() is safe here only for a non-sleeping GPIO controller.
 */
static irqreturn_t gpio_demo_irq(int irq, void *data)
{
    unsigned long flags;
    int value = gpio_get_value(input_gpio);

    spin_lock_irqsave(&irq_state_lock, flags);
    last_input = !!value;
    spin_unlock_irqrestore(&irq_state_lock, flags);
    atomic_inc(&irq_events);
    wake_up_interruptible(&event_wait);
    return IRQ_HANDLED;
}

/* open() is called by VFS after miscdevice routes the character device. */
static int gpio_demo_open(struct inode *inode, struct file *file)
{
    struct gpio_reader *reader = kzalloc(sizeof(*reader), GFP_KERNEL);
    if (!reader)
        return -ENOMEM;
    reader->seen = (unsigned int)atomic_read(&irq_events);
    file->private_data = reader;
    return 0;
}

static int gpio_demo_release(struct inode *inode, struct file *file)
{
    kfree(file->private_data);
    return 0;
}

/* PROCESS CONTEXT: wait for an input edge, then snapshot shared state.
 * Copying to user space happens after releasing all locks.
 */
static ssize_t gpio_demo_read(struct file *file, char __user *buf,
                              size_t count, loff_t *ppos)
{
    struct gpio_reader *reader = file->private_data;
    unsigned long flags;
    unsigned int events;
    char line[96];
    int input, output, len, ret;

    if (!count)
        return 0;
    if (file->f_flags & O_NONBLOCK) {
        if ((unsigned int)atomic_read(&irq_events) == reader->seen)
            return -EAGAIN;
    } else {
        ret = wait_event_interruptible(event_wait,
            (unsigned int)atomic_read(&irq_events) != reader->seen);
        if (ret)
            return ret;
    }

    spin_lock_irqsave(&irq_state_lock, flags);
    input = last_input;
    events = (unsigned int)atomic_read(&irq_events);
    spin_unlock_irqrestore(&irq_state_lock, flags);

    mutex_lock(&output_mutex);
    output = output_value;
    mutex_unlock(&output_mutex);

    len = scnprintf(line, sizeof(line), "events=%u input=%d output=%d\n",
                    events, input, output);
    if (count < len)
        return -EINVAL;
    if (copy_to_user(buf, line, len))
        return -EFAULT;
    reader->seen = events;
    return len;
}

/* PROCESS CONTEXT: write '0' or '1' to control the output GPIO.
 * gpio_set_value_cansleep() may sleep, so use a mutex rather than a spinlock.
 */
static ssize_t gpio_demo_write(struct file *file, const char __user *buf,
                               size_t count, loff_t *ppos)
{
    char input[2];
    int value;

    if (count != 1 && count != 2)
        return -EINVAL;
    if (copy_from_user(input, buf, count))
        return -EFAULT;
    if (input[0] != '0' && input[0] != '1')
        return -EINVAL;
    if (count == 2 && input[1] != '\n')
        return -EINVAL;
    value = input[0] - '0';

    mutex_lock(&output_mutex);
    gpio_set_value_cansleep(output_gpio, value);
    output_value = value;
    mutex_unlock(&output_mutex);
    return count;
}

/* poll()/select() can wait for an IRQ instead of repeatedly reading. */
static __poll_t gpio_demo_poll(struct file *file, poll_table *wait)
{
    struct gpio_reader *reader = file->private_data;
    poll_wait(file, &event_wait, wait);
    if ((unsigned int)atomic_read(&irq_events) != reader->seen)
        return EPOLLIN | EPOLLRDNORM;
    return 0;
}

/* File operations only define callbacks. They do not register a device. */
static const struct file_operations gpio_demo_fops = {
    .owner = THIS_MODULE,
    .open = gpio_demo_open,
    .release = gpio_demo_release,
    .read = gpio_demo_read,
    .write = gpio_demo_write,
    .poll = gpio_demo_poll,
    .llseek = no_llseek,
};

/* Miscdevice associates the name with fops and allocates a dynamic minor
 * under character-device major 10. No manual cdev_add() is needed.
 */
static struct miscdevice gpio_demo_misc = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "gpio_irq_demo",
    .fops = &gpio_demo_fops,
    .mode = 0600,
};

/* Request the GPIO resources and the real hardware IRQ before exposing the
 * character device. On failure, release resources in reverse order.
 */
static int __init gpio_demo_init(void)
{
    int ret;
    if (input_gpio < 0 || output_gpio < 0 || input_gpio == output_gpio)
        return -EINVAL;
    ret = gpio_request(input_gpio, "gpio_irq_demo_input");
    if (ret)
        return ret;
    ret = gpio_request(output_gpio, "gpio_irq_demo_output");
    if (ret)
        goto free_input;
    if (gpio_cansleep(input_gpio)) {
        pr_err("gpio_irq_demo: input GPIO cannot sleep in hard IRQ\n");
        ret = -EINVAL;
        goto free_output;
    }
    ret = gpio_direction_input(input_gpio);
    if (ret)
        goto free_output;
    ret = gpio_direction_output(output_gpio, 0);
    if (ret)
        goto free_output;
    last_input = !!gpio_get_value(input_gpio);
    irq_number = gpio_to_irq(input_gpio);
    if (irq_number < 0) {
        ret = irq_number;
        goto free_output;
    }
    ret = request_irq(irq_number, gpio_demo_irq,
                      IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING,
                      "gpio_irq_demo", &gpio_demo_misc);
    if (ret)
        goto free_output;

    /* THIS is the actual device registration. On systems using devtmpfs or
     * udev, /dev/gpio_irq_demo is normally created automatically.
     */
    ret = misc_register(&gpio_demo_misc);
    if (ret)
        goto free_irq;
    pr_info("gpio_irq_demo: registered input=%d output=%d irq=%d\n",
            input_gpio, output_gpio, irq_number);
    return 0;
free_irq:
    free_irq(irq_number, &gpio_demo_misc);
free_output:
    gpio_free(output_gpio);
free_input:
    gpio_free(input_gpio);
    return ret;
}

/* Remove user interface, synchronize with IRQ and free GPIO resources. */
static void __exit gpio_demo_exit(void)
{
    misc_deregister(&gpio_demo_misc);
    free_irq(irq_number, &gpio_demo_misc);
    gpio_set_value_cansleep(output_gpio, 0);
    gpio_free(output_gpio);
    gpio_free(input_gpio);
    pr_info("gpio_irq_demo: unloaded\n");
}
module_init(gpio_demo_init);
module_exit(gpio_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Educational GPIO char driver: IRQ spinlock, mutex, atomic counter");
