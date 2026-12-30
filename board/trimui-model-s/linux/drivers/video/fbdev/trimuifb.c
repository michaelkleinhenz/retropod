// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Framebuffer driver for the TrimUI Model S (Allwinner F1C200s)
 *
 * Display engine backend layer 3 -> TCON0 -> 320x240 panel on a 6 bit serial
 * RGB bus (three clocks per pixel). The panel controller is set up over a
 * 3-wire, 9 bit SPI bus on GPIOs. Two panel versions exist, ILI9342 and GC9308,
 * told apart by ID register 0x04.
 *
 * Register values come from a dump of the running stock firmware.
 */

#include <linux/backlight.h>
#include <linux/bitfield.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/fb.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/wait.h>

#define WIDTH		320
#define HEIGHT		240
#define BUFFERS		3
#define LINE_BYTES	(WIDTH * 2)
#define FB_BYTES	(LINE_BYTES * HEIGHT * BUFFERS)

/* TCON */
#define TCON_CTRL		0x000
#define TCON_INT0		0x004
#define  TCON_INT0_VB_EN	BIT(31)
#define  TCON_INT0_VB_FLAG	BIT(15)
#define TCON_INT1		0x008
#define TCON_FRM_CTRL		0x010
#define TCON_FRM_SEED		0x014	/* 6 registers */
#define TCON_FRM_TABLE		0x02c	/* 4 registers */
#define TCON0_CTRL		0x040
#define  TCON0_CTRL_DELAY	(27 << 4)
#define TCON0_DCLK		0x044
#define TCON0_ACTIVE		0x048
#define TCON0_HTIMING		0x04c
#define TCON0_VTIMING		0x050
#define TCON0_SYNC		0x054
#define TCON0_HV_IF		0x058
#define  TCON0_HV_SERIAL_RGB	BIT(31)
#define TCON0_CPU_IF		0x060
#define TCON0_IO_POL		0x088
#define TCON0_IO_TRI		0x08c

/* Timing in bus clocks (3 per pixel) and lines, as used by stock */
#define DCLK_DIV	15
#define HTOTAL		1140
#define HBP		38
#define HSW		18
#define VTOTAL		277
#define VBP		6
#define VSW		4

/* Display engine backend, layer 3 */
#define DEBE_REGS		0x800
#define DEBE_REGS_END		0x1000
#define DEBE_MODE		0x800
#define  DEBE_MODE_EN		BIT(0)
#define  DEBE_MODE_START	BIT(1)
#define  DEBE_MODE_LAYER3	BIT(11)
#define DEBE_OUT_SIZE		0x808
#define DEBE_LAY3_SIZE		0x81c
#define DEBE_LAY3_POS		0x82c
#define DEBE_LAY3_STRIDE	0x84c	/* bits */
#define DEBE_LAY3_ADDR_L	0x85c	/* address in bits */
#define DEBE_LAY_ADDR_H		0x860
#define DEBE_LOAD		0x870
#define  DEBE_LOAD_NOW		BIT(0)
#define  DEBE_LOAD_MANUAL	BIT(1)
#define DEBE_LAY3_ATTR0		0x89c
#define  DEBE_LAY3_ATTR0_STOCK	0x8c00	/* pipe 1, priority 3 */
#define DEBE_LAY3_ATTR1		0x8ac
#define  DEBE_FMT_RGB565	(5 << 8)

#define SIZE(w, h)	((((h) - 1) << 16) | ((w) - 1))

enum { PANEL_AUTO, PANEL_ILI9342, PANEL_GC9308 };

static int panel;
module_param(panel, int, 0444);
MODULE_PARM_DESC(panel, "0: detect, 1: ILI9342, 2: GC9308");

static int refresh;		/* mHz, 0: stock timing */

struct trimuifb {
	struct device *dev;
	struct fb_info *info;
	void __iomem *tcon, *debe;
	struct clk_bulk_data clks[5];
	struct clk *tcon_clk;
	struct reset_control *rst_lcd, *rst_debe;
	struct gpio_desc *scl, *sda, *cs, *reset;
	struct backlight_device *backlight;
	dma_addr_t dma;
	wait_queue_head_t wait;
	unsigned int vblanks;
	u32 palette[16];
};

static struct trimuifb *the_display;

static unsigned int htotal_for(struct trimuifb *p)
{
	/* 19.8 MHz bus clock, kept as clock / 100 to stay within 32 bits */
	unsigned int clk = clk_get_rate(p->tcon_clk) / DCLK_DIV / 100;

	return refresh ? DIV_ROUND_CLOSEST(clk * 1000, VTOTAL * (refresh / 100)) : HTOTAL;
}

static void set_htiming(struct trimuifb *p)
{
	writel(((htotal_for(p) - 1) << 16) | (HBP - 1), p->tcon + TCON0_HTIMING);
}

/* Lets an emulator match the panel to its console, for example 59727 for GBA */
static int refresh_set(const char *val, const struct kernel_param *kp)
{
	int mhz, ret = kstrtoint(val, 0, &mhz);

	if (ret)
		return ret;
	if (mhz && (mhz < 50000 || mhz > 70000))
		return -EINVAL;
	refresh = mhz;
	if (the_display)
		set_htiming(the_display);
	return 0;
}

static const struct kernel_param_ops refresh_ops = {
	.set = refresh_set,
	.get = param_get_int,
};
module_param_cb(refresh, &refresh_ops, &refresh, 0644);
MODULE_PARM_DESC(refresh, "refresh rate in mHz, 50000 to 70000, 0: stock (62702)");

/* Panel commands: command, number of data bytes, data. 0xff 0xff ends the list. */
#define END		0xff, 0xff
#define DELAY_120	0xff, 0xfe

static const u8 ili9342_init[] = {
	0xc8, 3, 0xff, 0x93, 0x42,		/* unlock extended commands */
	0xc0, 2, 0x12, 0x12,
	0xc5, 1, 0xfd,
	0x36, 1, 0x00,
	0x2a, 4, 0x00, 0x00, 0x01, 0x3f,
	0x2b, 4, 0x00, 0x00, 0x00, 0xef,
	0x3a, 1, 0x55,
	0xb0, 1, 0xb1,
	0xf6, 3, 0x09, 0x00, 0x03,		/* RGB interface, 6 bit, 3 transfers */
	0xb5, 4, 0x02, 0x06, 0x0a, 0x26,
	0xe0, 15, 0x00, 0x05, 0x08, 0x04, 0x13, 0x0a, 0x34, 0x8a,
		  0x46, 0x07, 0x0e, 0x0a, 0x1b, 0x1d, 0x0f,
	0xe1, 15, 0x0c, 0x05, 0x08, 0x04, 0x13, 0x0a, 0x34, 0x8a,
		  0x46, 0x07, 0x0e, 0x0a, 0x1b, 0x1d, 0x0f,
	0x21, 0,
	0x11, 0,
	DELAY_120,
	0x29, 0,
	END
};

static const u8 gc9308_init[] = {
	0xfe, 0,
	0xef, 0,
	0x36, 1, 0x40,
	0x3a, 1, 0x55,
	0x84, 1, 0x04,
	0x86, 1, 0xfb,
	0x87, 1, 0x79,
	0x89, 1, 0x0b,
	0x8a, 1, 0x20,
	0x8b, 1, 0x80,
	0x8d, 1, 0x3b,
	0x8e, 1, 0xcf,
	0xec, 3, 0x33, 0x02, 0x4c,
	0x98, 1, 0x3e,
	0x9c, 1, 0x4b,
	0x99, 1, 0x3e,
	0x9d, 1, 0x4b,
	0x9b, 1, 0x55,
	0xe8, 2, 0x11, 0x00,
	0xff, 1, 0x62,
	0xc3, 1, 0x20,
	0xc4, 1, 0x03,
	0xc9, 1, 0x0a,
	0x3a, 1, 0x55,
	0x84, 1, 0x61,
	0x8a, 1, 0x40,
	0xf6, 1, 0xc7,
	0xb0, 1, 0x63,
	0xb5, 3, 0x02, 0x02, 0x14,
	0xf0, 6, 0x4a, 0x10, 0x0a, 0x0a, 0x26, 0x39,
	0xf2, 6, 0x4a, 0x10, 0x0a, 0x0a, 0x26, 0x39,
	0xf1, 6, 0x50, 0x8f, 0xaf, 0x3b, 0x3f, 0x7f,
	0xf3, 6, 0x50, 0x8f, 0xaf, 0x3b, 0x3f, 0x7f,
	0xba, 1, 0x0a,
	0x35, 1, 0x00,
	0x21, 0,
	0xfe, 0,
	0xee, 0,
	0x11, 0,
	DELAY_120,
	0x29, 0,
	0x2c, 0,
	END
};

static void panel_clock_out(struct trimuifb *p, int bit)
{
	gpiod_set_raw_value(p->scl, 0);
	gpiod_set_raw_value(p->sda, bit);
	udelay(2);
	gpiod_set_raw_value(p->scl, 1);
	udelay(2);
}

static void panel_write(struct trimuifb *p, int is_data, u8 val)
{
	int i;

	gpiod_set_raw_value(p->cs, 0);
	udelay(2);
	panel_clock_out(p, is_data);
	for (i = 7; i >= 0; i--)
		panel_clock_out(p, (val >> i) & 1);
	gpiod_set_raw_value(p->cs, 1);
	udelay(20);
}

static u32 panel_read_id(struct trimuifb *p)
{
	u32 id = 0;
	int i;

	panel_write(p, 0, 0x04);
	gpiod_direction_input(p->sda);
	gpiod_set_raw_value(p->cs, 0);
	udelay(2);
	gpiod_set_raw_value(p->scl, 0);
	gpiod_set_raw_value(p->scl, 1);
	udelay(2);
	for (i = 0; i < 32; i++) {
		gpiod_set_raw_value(p->scl, 0);
		udelay(2);
		id = (id << 1) | !!gpiod_get_raw_value(p->sda);
		udelay(2);
		gpiod_set_raw_value(p->scl, 1);
	}
	gpiod_set_raw_value(p->cs, 1);
	gpiod_direction_output_raw(p->sda, 1);
	udelay(20);
	return id;
}

static void panel_reset(struct trimuifb *p)
{
	gpiod_set_raw_value(p->reset, 1);
	msleep(20);
	gpiod_set_raw_value(p->reset, 0);
	msleep(20);
	gpiod_set_raw_value(p->reset, 1);
	msleep(140);
}

static void panel_init(struct trimuifb *p)
{
	const u8 *seq;
	int type = panel;
	u32 id;

	panel_reset(p);
	id = panel_read_id(p);
	if (type != PANEL_ILI9342 && type != PANEL_GC9308) {
		if (id >> 24 == 0xe3)
			type = PANEL_ILI9342;
		else if (id == 0 || id == 0xffffffff)
			type = PANEL_ILI9342;	/* no answer: assume the later one */
		else
			type = PANEL_GC9308;
	}
	dev_info(p->dev, "panel id %08x, using %s\n", id,
		 type == PANEL_ILI9342 ? "ILI9342" : "GC9308");
	panel_reset(p);

	for (seq = type == PANEL_ILI9342 ? ili9342_init : gc9308_init; ; ) {
		u8 cmd = seq[0], n = seq[1];

		if (cmd == 0xff && n == 0xff)
			break;
		seq += 2;
		if (cmd == 0xff && n == 0xfe) {
			msleep(120);
			continue;
		}
		panel_write(p, 0, cmd);
		while (n--)
			panel_write(p, 1, *seq++);
	}
	msleep(20);
	gpiod_set_raw_value(p->scl, 0);
	gpiod_set_raw_value(p->sda, 0);
}

static void debe_set_address(struct trimuifb *p, dma_addr_t addr)
{
	u64 bits = (u64)addr * 8;

	writel(lower_32_bits(bits), p->debe + DEBE_LAY3_ADDR_L);
	writel(upper_32_bits(bits) << 24, p->debe + DEBE_LAY_ADDR_H);
	writel(DEBE_LOAD_MANUAL | DEBE_LOAD_NOW, p->debe + DEBE_LOAD);
}

static void hw_start(struct trimuifb *p)
{
	static const u32 seed[] = { 1, 3, 5, 7, 11, 13 };
	static const u32 table[] = { 0x01010000, 0x15151111, 0x57575555, 0x7f7f7777 };
	int i;

	/* Backend: registers are undefined after reset */
	for (i = DEBE_REGS; i < DEBE_REGS_END; i += 4)
		writel(0, p->debe + i);
	writel(DEBE_LOAD_MANUAL, p->debe + DEBE_LOAD);
	writel(DEBE_MODE_EN, p->debe + DEBE_MODE);
	writel(SIZE(WIDTH, HEIGHT), p->debe + DEBE_OUT_SIZE);
	writel(SIZE(WIDTH, HEIGHT), p->debe + DEBE_LAY3_SIZE);
	writel(0, p->debe + DEBE_LAY3_POS);
	writel(LINE_BYTES * 8, p->debe + DEBE_LAY3_STRIDE);
	writel(DEBE_LAY3_ATTR0_STOCK, p->debe + DEBE_LAY3_ATTR0);
	writel(DEBE_FMT_RGB565, p->debe + DEBE_LAY3_ATTR1);
	writel(DEBE_MODE_EN | DEBE_MODE_START | DEBE_MODE_LAYER3, p->debe + DEBE_MODE);
	debe_set_address(p, p->dma);

	/* Timing controller */
	writel(0, p->tcon + TCON_CTRL);
	writel(0, p->tcon + TCON_INT0);
	writel(0, p->tcon + TCON_INT1);
	for (i = 0; i < ARRAY_SIZE(seed); i++)
		writel(seed[i], p->tcon + TCON_FRM_SEED + i * 4);
	for (i = 0; i < ARRAY_SIZE(table); i++)
		writel(table[i], p->tcon + TCON_FRM_TABLE + i * 4);
	writel(BIT(31), p->tcon + TCON_FRM_CTRL);	/* dither to 6 bit */
	writel(0xf0000000 | DCLK_DIV, p->tcon + TCON0_DCLK);
	writel(((WIDTH - 1) << 16) | (HEIGHT - 1), p->tcon + TCON0_ACTIVE);
	set_htiming(p);
	writel(((VTOTAL * 2) << 16) | (VBP - 1), p->tcon + TCON0_VTIMING);
	writel(((HSW - 1) << 16) | (VSW - 1), p->tcon + TCON0_SYNC);
	writel(TCON0_HV_SERIAL_RGB, p->tcon + TCON0_HV_IF);
	writel(0, p->tcon + TCON0_CPU_IF);
	writel(0, p->tcon + TCON0_IO_POL);
	writel(0xe0000000, p->tcon + TCON0_IO_TRI);
	writel(BIT(31) | TCON0_CTRL_DELAY, p->tcon + TCON0_CTRL);
	writel(BIT(31), p->tcon + TCON_CTRL);
	writel(TCON_INT0_VB_EN, p->tcon + TCON_INT0);
}

static void hw_stop(struct trimuifb *p)
{
	writel(0, p->tcon + TCON_INT0);
	writel(0, p->tcon + TCON0_CTRL);
	writel(0, p->tcon + TCON_CTRL);
	writel(0, p->debe + DEBE_MODE);
}

static irqreturn_t trimuifb_irq(int irq, void *data)
{
	struct trimuifb *p = data;

	if (!(readl(p->tcon + TCON_INT0) & TCON_INT0_VB_FLAG))
		return IRQ_NONE;
	writel(TCON_INT0_VB_EN, p->tcon + TCON_INT0);
	WRITE_ONCE(p->vblanks, p->vblanks + 1);
	wake_up_interruptible(&p->wait);
	return IRQ_HANDLED;
}

static int trimuifb_check_var(struct fb_var_screeninfo *var, struct fb_info *info)
{
	if (var->xres > WIDTH || var->yres > HEIGHT || var->bits_per_pixel > 16)
		return -EINVAL;
	if (var->xres_virtual > WIDTH || var->yres_virtual > HEIGHT * BUFFERS)
		return -EINVAL;
	if (var->yoffset + HEIGHT > HEIGHT * BUFFERS)
		return -EINVAL;

	var->xres = var->xres_virtual = WIDTH;
	var->yres = HEIGHT;
	if (var->yres_virtual < HEIGHT)
		var->yres_virtual = HEIGHT;
	var->xoffset = 0;
	var->bits_per_pixel = 16;
	var->grayscale = 0;
	var->red = (struct fb_bitfield){ .offset = 11, .length = 5 };
	var->green = (struct fb_bitfield){ .offset = 5, .length = 6 };
	var->blue = (struct fb_bitfield){ .offset = 0, .length = 5 };
	var->transp = (struct fb_bitfield){ };
	return 0;
}

/* The new buffer is shown from the next vertical blank on */
static int trimuifb_pan(struct fb_var_screeninfo *var, struct fb_info *info)
{
	struct trimuifb *p = info->par;

	if (var->xoffset || var->yoffset + HEIGHT > HEIGHT * BUFFERS)
		return -EINVAL;
	wmb(); /* flush write-combined pixels before switching to them */
	debe_set_address(p, p->dma + var->yoffset * LINE_BYTES);
	return 0;
}

static int trimuifb_ioctl(struct fb_info *info, unsigned int cmd, unsigned long arg)
{
	struct trimuifb *p = info->par;
	unsigned int start = READ_ONCE(p->vblanks);
	long ret;

	if (cmd != FBIO_WAITFORVSYNC)
		return -ENOTTY;
	ret = wait_event_interruptible_timeout(p->wait,
			READ_ONCE(p->vblanks) != start, msecs_to_jiffies(100));
	return ret < 0 ? ret : ret ? 0 : -ETIMEDOUT;
}

static int trimuifb_setcolreg(unsigned int regno, unsigned int r, unsigned int g,
			      unsigned int b, unsigned int t, struct fb_info *info)
{
	struct trimuifb *p = info->par;

	if (regno >= 16)
		return -EINVAL;
	p->palette[regno] = (r & 0xf800) | ((g & 0xfc00) >> 5) | (b >> 11);
	return 0;
}

static int trimuifb_blank(int blank, struct fb_info *info)
{
	struct trimuifb *p = info->par;

	if (blank == FB_BLANK_UNBLANK)
		backlight_enable(p->backlight);
	else
		backlight_disable(p->backlight);
	return 0;
}

static int trimuifb_mmap(struct fb_info *info, struct vm_area_struct *vma)
{
	struct trimuifb *p = info->par;

	return dma_mmap_wc(p->dev, vma, info->screen_buffer, p->dma, info->fix.smem_len);
}

static const struct fb_ops trimuifb_ops = {
	.owner		= THIS_MODULE,
	__FB_DEFAULT_DMAMEM_OPS_RDWR,
	__FB_DEFAULT_DMAMEM_OPS_DRAW,
	.fb_check_var	= trimuifb_check_var,
	.fb_pan_display	= trimuifb_pan,
	.fb_ioctl	= trimuifb_ioctl,
	.fb_setcolreg	= trimuifb_setcolreg,
	.fb_blank	= trimuifb_blank,
	.fb_mmap	= trimuifb_mmap,
};

static void trimuifb_clk_off(void *data)
{
	struct trimuifb *p = data;

	clk_bulk_disable_unprepare(ARRAY_SIZE(p->clks), p->clks);
	reset_control_assert(p->rst_debe);
	reset_control_assert(p->rst_lcd);
}

static void trimuifb_free_info(void *data)
{
	framebuffer_release(data);
}

static int trimuifb_probe(struct platform_device *pdev)
{
	static const char * const clk_names[] = {
		"lcd-ahb", "debe-ahb", "debe-ram", "debe-mod", "tcon",
	};
	static const char * const lines[] = { "cs", "scl", "sda", "reset" };
	struct device *dev = &pdev->dev;
	struct fb_info *info;
	struct trimuifb *p;
	int i, irq, ret;

	info = framebuffer_alloc(sizeof(*p), dev);
	if (!info)
		return -ENOMEM;
	ret = devm_add_action_or_reset(dev, trimuifb_free_info, info);
	if (ret)
		return ret;
	p = info->par;
	p->dev = dev;
	p->info = info;
	init_waitqueue_head(&p->wait);
	platform_set_drvdata(pdev, p);

	p->tcon = devm_platform_ioremap_resource_byname(pdev, "tcon");
	if (IS_ERR(p->tcon))
		return PTR_ERR(p->tcon);
	p->debe = devm_platform_ioremap_resource_byname(pdev, "debe");
	if (IS_ERR(p->debe))
		return PTR_ERR(p->debe);
	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;

	p->backlight = devm_of_find_backlight(dev);
	if (IS_ERR(p->backlight))
		return dev_err_probe(dev, PTR_ERR(p->backlight), "backlight\n");

	for (i = 0; i < ARRAY_SIZE(clk_names); i++)
		p->clks[i].id = clk_names[i];
	ret = devm_clk_bulk_get(dev, ARRAY_SIZE(p->clks), p->clks);
	if (ret)
		return dev_err_probe(dev, ret, "clocks\n");
	p->tcon_clk = p->clks[4].clk;
	p->rst_lcd = devm_reset_control_get_exclusive(dev, "lcd");
	if (IS_ERR(p->rst_lcd))
		return dev_err_probe(dev, PTR_ERR(p->rst_lcd), "lcd reset\n");
	p->rst_debe = devm_reset_control_get_exclusive(dev, "debe");
	if (IS_ERR(p->rst_debe))
		return dev_err_probe(dev, PTR_ERR(p->rst_debe), "debe reset\n");

	/* All panel lines are driven by raw level, see panel_write() */
	for (i = 0; i < ARRAY_SIZE(lines); i++) {
		struct gpio_desc *gpio = devm_gpiod_get(dev, lines[i], GPIOD_ASIS);

		if (IS_ERR(gpio))
			return dev_err_probe(dev, PTR_ERR(gpio), "%s GPIO\n", lines[i]);
		*(struct gpio_desc **[]){ &p->cs, &p->scl, &p->sda, &p->reset }[i] = gpio;
	}
	gpiod_direction_output_raw(p->cs, 1);
	gpiod_direction_output_raw(p->scl, 1);
	gpiod_direction_output_raw(p->sda, 1);
	gpiod_direction_output_raw(p->reset, 1);

	info->screen_buffer = dmam_alloc_attrs(dev, FB_BYTES, &p->dma, GFP_KERNEL,
					       DMA_ATTR_WRITE_COMBINE);
	if (!info->screen_buffer)
		return -ENOMEM;
	memset(info->screen_buffer, 0, FB_BYTES);

	reset_control_deassert(p->rst_lcd);
	reset_control_deassert(p->rst_debe);
	ret = clk_bulk_prepare_enable(ARRAY_SIZE(p->clks), p->clks);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, trimuifb_clk_off, p);
	if (ret)
		return ret;

	hw_start(p);
	ret = devm_request_irq(dev, irq, trimuifb_irq, 0, "trimuifb", p);
	if (ret) {
		hw_stop(p);
		return ret;
	}
	panel_init(p);

	strscpy(info->fix.id, "trimuifb", sizeof(info->fix.id));
	info->fix.type = FB_TYPE_PACKED_PIXELS;
	info->fix.visual = FB_VISUAL_TRUECOLOR;
	info->fix.ypanstep = 1;
	info->fix.line_length = LINE_BYTES;
	info->fix.smem_start = p->dma;
	info->fix.smem_len = FB_BYTES;
	info->screen_size = FB_BYTES;
	info->fbops = &trimuifb_ops;
	info->flags = FBINFO_VIRTFB | FBINFO_HWACCEL_YPAN;
	info->pseudo_palette = p->palette;
	info->var.xres = info->var.xres_virtual = WIDTH;
	info->var.yres = HEIGHT;
	info->var.yres_virtual = HEIGHT * BUFFERS;
	info->var.width = 41;
	info->var.height = 31;
	info->var.pixclock = 151515;	/* 6.6 MHz pixel clock */
	info->var.hsync_len = HSW / 3;
	info->var.left_margin = (HBP - HSW) / 3;
	info->var.right_margin = (HTOTAL - HBP) / 3 - WIDTH;
	info->var.vsync_len = VSW;
	info->var.upper_margin = VBP - VSW;
	info->var.lower_margin = VTOTAL - VBP - HEIGHT;
	info->var.activate = FB_ACTIVATE_NOW;
	trimuifb_check_var(&info->var, info);

	ret = fb_alloc_cmap(&info->cmap, 16, 0);
	if (!ret)
		ret = register_framebuffer(info);
	if (ret) {
		fb_dealloc_cmap(&info->cmap);
		hw_stop(p);
		return ret;
	}
	the_display = p;
	/* Nothing else turns it on: with a phandle it starts in the state U-Boot left the PWM */
	backlight_enable(p->backlight);
	dev_info(dev, "TCON clock %lu Hz, %u clocks per line\n",
		 clk_get_rate(p->tcon_clk), htotal_for(p));
	return 0;
}

static void trimuifb_remove(struct platform_device *pdev)
{
	struct trimuifb *p = platform_get_drvdata(pdev);

	the_display = NULL;
	unregister_framebuffer(p->info);
	fb_dealloc_cmap(&p->info->cmap);
	hw_stop(p);
}

static const struct of_device_id trimuifb_of_match[] = {
	{ .compatible = "trimui,model-s-display" },
	{ }
};
MODULE_DEVICE_TABLE(of, trimuifb_of_match);

static struct platform_driver trimuifb_driver = {
	.probe	= trimuifb_probe,
	.remove	= trimuifb_remove,
	.driver	= {
		.name		= "trimuifb",
		.of_match_table	= trimuifb_of_match,
	},
};
module_platform_driver(trimuifb_driver);

MODULE_DESCRIPTION("TrimUI Model S framebuffer driver");
MODULE_LICENSE("GPL");
