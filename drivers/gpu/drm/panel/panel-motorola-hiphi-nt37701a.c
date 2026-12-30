// SPDX-License-Identifier: GPL-2.0-only
/*
 * Tianma 6.67" 1080x2400 AMOLED command mode panel with a Novatek NT37701A
 * controller, as fitted to the Motorola Edge 30 Pro (hiphi).
 *
 * Init sequence and timings are from Motorola's published device tree
 * (tianma_nt37701A_667_1080x2400_dsc_cmd_v1).
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/devm-helpers.h>
#include <linux/gpio/consumer.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/regulator/consumer.h>
#include <linux/workqueue.h>

#include <video/mipi_display.h>

#include <drm/display/drm_dsc.h>
#include <drm/display/drm_dsc_helper.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>

/* Highest level outside high brightness mode, from the vendor's HBM off command */
#define NT37701A_MAX_BRIGHTNESS		0x0c7d
#define NT37701A_DEFAULT_BRIGHTNESS	0x0400

static unsigned int refresh = 120;
module_param(refresh, uint, 0444);
MODULE_PARM_DESC(refresh, "Refresh rate in Hz: 60 or 120 (default)");

/*
 * Always-on display. While this is set, turning the output off leaves the
 * panel lit: it goes on showing the last frame out of its own memory, at 60 Hz
 * and the brightness it had, while the host powers down. The vendor describes
 * no low power mode for this panel, so it stays in its normal one. The output
 * may come back for single frames, such as a clock's next minute. Cleared, the
 * next time the output turns on returns the panel to normal.
 */
static bool ambient;
static int nt37701a_set_ambient(const char *val, const struct kernel_param *kp);
static const struct kernel_param_ops nt37701a_ambient_ops = {
	.set = nt37701a_set_ambient,
	.get = param_get_bool,
};
module_param_cb(ambient, &nt37701a_ambient_ops, &ambient, 0644);
MODULE_PARM_DESC(ambient, "Keep showing the last frame while the output is off");

struct nt37701a {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct drm_dsc_config dsc;
	struct gpio_desc *reset_gpio;
	struct regulator_bulk_data *supplies;
	bool booted;
	/* Guards the state below against the ambient parameter */
	struct mutex lock;
	bool enabled;
	/* Left lit and powered by the last disable */
	bool retained;
	/* Runs at the always-on rate */
	bool slow;
	/* Sends the brightness again after the output came on */
	struct delayed_work brightness_work;
	unsigned int brightness_repeats;
};

/* The one panel, for the ambient parameter */
static struct nt37701a *nt37701a_panel;
static DEFINE_MUTEX(nt37701a_panel_lock);

/* Vendor power-up order */
static const struct regulator_bulk_data nt37701a_supplies[] = {
	{ .supply = "vddio" },
	{ .supply = "vdd" },
	{ .supply = "vci" },
};

static inline struct nt37701a *to_nt37701a(struct drm_panel *panel)
{
	return container_of(panel, struct nt37701a, panel);
}

static void nt37701a_reset(struct nt37701a *ctx)
{
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(11000, 12000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(11000, 12000);
}

static void nt37701a_set_rate(struct mipi_dsi_multi_context *ctx, bool slow)
{
	/* 1 = 60 Hz, 2 = 120 Hz, 3 = 90 Hz, 4 = 144 Hz, 8 = 48 Hz */
	mipi_dsi_dcs_write_var_seq_multi(ctx, 0x2f, slow ? 0x01 : 0x02);
}

static void nt37701a_set_refresh(struct mipi_dsi_multi_context *ctx)
{
	nt37701a_set_rate(ctx, refresh == 60);
}

/*
 * A brightness written while the output comes on does not reliably stick, and
 * after the always-on display nothing else would raise it again.
 */
static void nt37701a_repeat_brightness(struct nt37701a *ctx)
{
	lockdep_assert_held(&ctx->lock);
	ctx->brightness_repeats = 4;
	mod_delayed_work(system_wq, &ctx->brightness_work, msecs_to_jiffies(60));
}

static void nt37701a_brightness_work(struct work_struct *work)
{
	struct nt37701a *ctx = container_of(to_delayed_work(work),
					    struct nt37701a, brightness_work);

	backlight_update_status(ctx->panel.backlight);

	guard(mutex)(&ctx->lock);
	if (ctx->enabled && ctx->brightness_repeats && --ctx->brightness_repeats)
		mod_delayed_work(system_wq, &ctx->brightness_work,
				 msecs_to_jiffies(250));
}

/* Between the always-on rate and the normal one */
static int nt37701a_set_slow(struct nt37701a *ctx, bool slow)
{
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	lockdep_assert_held(&ctx->lock);
	if (ctx->slow == slow)
		return 0;

	nt37701a_set_rate(&dsi_ctx, slow || refresh == 60);
	if (!dsi_ctx.accum_err)
		ctx->slow = slow;

	return dsi_ctx.accum_err;
}

static int nt37701a_set_ambient(const char *val, const struct kernel_param *kp)
{
	struct nt37701a *ctx;
	bool on;
	int ret;

	ret = kstrtobool(val, &on);
	if (ret)
		return ret;

	guard(mutex)(&nt37701a_panel_lock);
	WRITE_ONCE(ambient, on);
	ctx = nt37701a_panel;
	if (on || !ctx)
		return 0;

	/* Cleared while the output shows a single frame: it now stays on */
	guard(mutex)(&ctx->lock);
	if (!ctx->enabled)
		return 0;
	nt37701a_repeat_brightness(ctx);
	return nt37701a_set_slow(ctx, false);
}

static void nt37701a_on(struct mipi_dsi_multi_context *ctx, u16 brightness)
{
	/* The controller ignores part of this in high speed mode */
	ctx->dsi->mode_flags |= MIPI_DSI_MODE_LPM;

	mipi_dsi_dcs_write_seq_multi(ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x6f, 0x05);
	mipi_dsi_dcs_write_seq_multi(ctx, 0xb5, 0x7f, 0x49, 0x20, 0x50);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x6f, 0x10);
	mipi_dsi_dcs_write_seq_multi(ctx, 0xb5, 0x20, 0x20, 0x20, 0x20, 0x20);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x6f, 0x1c);
	mipi_dsi_dcs_write_seq_multi(ctx, 0xc0, 0x15, 0x27, 0x38, 0x00, 0x49);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x6f, 0x2c);
	mipi_dsi_dcs_write_seq_multi(ctx, 0xb3, 0x09, 0xa0);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x5f, 0x80);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x3b, 0x00, 0x10, 0x00, 0x04);
	/* DSC on, with the decoder's own copy of the picture parameters */
	mipi_dsi_dcs_write_seq_multi(ctx, 0x90, 0x01);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x91,
				     0x89, 0x28, 0x00, 0x0c, 0xc2, 0x00, 0x03,
				     0x1c, 0x01, 0x7e, 0x00, 0x0f, 0x08, 0xbb,
				     0x04, 0x3d, 0x10, 0xf0);
	mipi_dsi_dcs_write_seq_multi(ctx, 0x03, 0x01);
	/*
	 * The vendor sends 0 here and raises it later, but a write from
	 * the backlight core's enable hook does not reliably stick.
	 */
	mipi_dsi_dcs_write_var_seq_multi(ctx, MIPI_DCS_SET_DISPLAY_BRIGHTNESS,
					 brightness >> 8, brightness & 0xff);
	mipi_dsi_dcs_write_seq_multi(ctx, MIPI_DCS_WRITE_CONTROL_DISPLAY, 0x20);
	mipi_dsi_dcs_set_tear_on_multi(ctx, MIPI_DSI_DCS_TEAR_MODE_VBLANK);
	mipi_dsi_dcs_set_column_address_multi(ctx, 0, 1080 - 1);
	mipi_dsi_dcs_set_page_address_multi(ctx, 0, 2400 - 1);
	nt37701a_set_refresh(ctx);
	mipi_dsi_dcs_exit_sleep_mode_multi(ctx);
	mipi_dsi_msleep(ctx, 120);
	mipi_dsi_dcs_write_seq_multi(ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x08);
	mipi_dsi_dcs_write_seq_multi(ctx, 0xe1, 0xa1, 0x03, 0x03, 0x03, 0x00);
	mipi_dsi_dcs_set_display_on_multi(ctx);
}

static int nt37701a_prepare(struct drm_panel *panel)
{
	struct nt37701a *ctx = to_nt37701a(panel);
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };
	struct drm_dsc_picture_parameter_set pps;
	int ret;

	/*
	 * The vendor's rate control table allows a QP of 8 in the first range,
	 * VESA's (and drm_dsc_helper's) only 4. The DSI host has just filled in
	 * the latter and the DPU has not read it yet, so fix it for both ends.
	 */
	ctx->dsc.rc_range_params[0].range_max_qp = 8;

	guard(mutex)(&ctx->lock);

	/* Still lit and set up */
	if (ctx->retained) {
		ctx->retained = false;
		if (!READ_ONCE(ambient))
			nt37701a_set_slow(ctx, false);
		ctx->enabled = true;
		return 0;
	}

	ret = regulator_bulk_enable(ARRAY_SIZE(nt37701a_supplies), ctx->supplies);
	if (ret < 0)
		return ret;
	usleep_range(10000, 11000);

	/* The bootloader has set up the panel already, so just pick the rate */
	if (ctx->booted) {
		ctx->booted = false;
		nt37701a_set_refresh(&dsi_ctx);
		ctx->slow = false;
		ctx->enabled = true;
		return 0;
	}

	nt37701a_reset(ctx);
	nt37701a_on(&dsi_ctx, panel->backlight->props.brightness);

	drm_dsc_pps_payload_pack(&pps, &ctx->dsc);
	mipi_dsi_picture_parameter_set_multi(&dsi_ctx, &pps);

	if (dsi_ctx.accum_err) {
		dev_err(panel->dev, "init failed: %d\n", dsi_ctx.accum_err);
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		regulator_bulk_disable(ARRAY_SIZE(nt37701a_supplies), ctx->supplies);
	} else {
		ctx->slow = false;
		ctx->enabled = true;
	}

	return dsi_ctx.accum_err;
}

static int nt37701a_enable(struct drm_panel *panel)
{
	struct nt37701a *ctx = to_nt37701a(panel);

	guard(mutex)(&ctx->lock);
	nt37701a_repeat_brightness(ctx);

	return 0;
}

static int nt37701a_disable(struct drm_panel *panel)
{
	struct nt37701a *ctx = to_nt37701a(panel);
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	guard(mutex)(&ctx->lock);
	ctx->enabled = false;

	/* A panel that does not take the slower rate goes dark as usual */
	if (READ_ONCE(ambient) && system_state == SYSTEM_RUNNING &&
	    !nt37701a_set_slow(ctx, true)) {
		ctx->retained = true;
		return 0;
	}

	ctx->dsi->mode_flags |= MIPI_DSI_MODE_LPM;
	mipi_dsi_dcs_set_display_off_multi(&dsi_ctx);
	mipi_dsi_dcs_enter_sleep_mode_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 120);

	return dsi_ctx.accum_err;
}

static int nt37701a_unprepare(struct drm_panel *panel)
{
	struct nt37701a *ctx = to_nt37701a(panel);

	guard(mutex)(&ctx->lock);
	if (ctx->retained)
		return 0;

	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	regulator_bulk_disable(ARRAY_SIZE(nt37701a_supplies), ctx->supplies);

	return 0;
}

/*
 * A command mode panel has no real blanking. The horizontal values set the
 * link rate instead, and are chosen to match the vendor's: 800 Mbps per lane
 * at 120 Hz and 400 Mbps at 60 Hz.
 */
static const struct drm_display_mode nt37701a_mode_60 = {
	.clock = (1080 + 124 + 16 + 32) * (2400 + 12 + 4 + 4) * 60 / 1000,
	.hdisplay = 1080,
	.hsync_start = 1080 + 124,
	.hsync_end = 1080 + 124 + 16,
	.htotal = 1080 + 124 + 16 + 32,
	.vdisplay = 2400,
	.vsync_start = 2400 + 12,
	.vsync_end = 2400 + 12 + 4,
	.vtotal = 2400 + 12 + 4 + 4,
	.width_mm = 69,
	.height_mm = 154,
	.type = DRM_MODE_TYPE_DRIVER,
};

static const struct drm_display_mode nt37701a_mode_120 = {
	.clock = (1080 + 124 + 16 + 32) * (2400 + 12 + 4 + 4) * 120 / 1000,
	.hdisplay = 1080,
	.hsync_start = 1080 + 124,
	.hsync_end = 1080 + 124 + 16,
	.htotal = 1080 + 124 + 16 + 32,
	.vdisplay = 2400,
	.vsync_start = 2400 + 12,
	.vsync_end = 2400 + 12 + 4,
	.vtotal = 2400 + 12 + 4 + 4,
	.width_mm = 69,
	.height_mm = 154,
	.type = DRM_MODE_TYPE_DRIVER,
};

static int nt37701a_get_modes(struct drm_panel *panel,
			      struct drm_connector *connector)
{
	return drm_connector_helper_get_modes_fixed(connector,
						    refresh == 60 ?
						    &nt37701a_mode_60 :
						    &nt37701a_mode_120);
}

static const struct drm_panel_funcs nt37701a_panel_funcs = {
	.prepare = nt37701a_prepare,
	.enable = nt37701a_enable,
	.disable = nt37701a_disable,
	.unprepare = nt37701a_unprepare,
	.get_modes = nt37701a_get_modes,
};

static int nt37701a_bl_update_status(struct backlight_device *bl)
{
	struct mipi_dsi_device *dsi = bl_get_data(bl);
	struct nt37701a *ctx = mipi_dsi_get_drvdata(dsi);
	int ret;

	guard(mutex)(&ctx->lock);

	/*
	 * Turning off into the always-on display keeps the level it has. With
	 * the output off nothing arrives, the next enable sends the level.
	 */
	if (!ctx->enabled || (READ_ONCE(ambient) && backlight_is_blank(bl)))
		return 0;

	dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;
	ret = mipi_dsi_dcs_set_display_brightness_large(dsi,
							backlight_get_brightness(bl));
	dsi->mode_flags |= MIPI_DSI_MODE_LPM;

	return ret < 0 ? ret : 0;
}

static const struct backlight_ops nt37701a_bl_ops = {
	.update_status = nt37701a_bl_update_status,
};

static int nt37701a_probe(struct mipi_dsi_device *dsi)
{
	const struct backlight_properties props = {
		.type = BACKLIGHT_RAW,
		.brightness = NT37701A_DEFAULT_BRIGHTNESS,
		.max_brightness = NT37701A_MAX_BRIGHTNESS,
	};
	struct device *dev = &dsi->dev;
	struct nt37701a *ctx;
	int ret;

	ctx = devm_drm_panel_alloc(dev, struct nt37701a, panel,
				   &nt37701a_panel_funcs, DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	ret = devm_mutex_init(dev, &ctx->lock);
	if (ret)
		return ret;

	ret = devm_delayed_work_autocancel(dev, &ctx->brightness_work,
					   nt37701a_brightness_work);
	if (ret)
		return ret;

	ret = devm_regulator_bulk_get_const(dev, ARRAY_SIZE(nt37701a_supplies),
					    nt37701a_supplies, &ctx->supplies);
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to get regulators\n");

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_ASIS);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "failed to get reset GPIO\n");
	/* If the bootloader has the panel running, leave it that way */
	ctx->booted = gpiod_get_direction(ctx->reset_gpio) == 0 &&
		      gpiod_get_value_cansleep(ctx->reset_gpio) == 0;
	ret = gpiod_direction_output(ctx->reset_gpio, !ctx->booted);
	if (ret)
		return dev_err_probe(dev, ret, "failed to set up reset\n");

	ctx->dsi = dsi;
	mipi_dsi_set_drvdata(dsi, ctx);

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_CLOCK_NON_CONTINUOUS | MIPI_DSI_MODE_LPM;

	/* The panel only takes compressed input */
	ctx->dsc.dsc_version_major = 1;
	ctx->dsc.dsc_version_minor = 1;
	ctx->dsc.slice_height = 12;
	ctx->dsc.slice_width = 1080;
	ctx->dsc.slice_count = 1;
	ctx->dsc.bits_per_component = 10;
	ctx->dsc.bits_per_pixel = 8 << 4; /* 4 fractional bits */
	ctx->dsc.block_pred_enable = true;
	dsi->dsc = &ctx->dsc;

	ctx->panel.prepare_prev_first = true;
	ctx->panel.backlight = devm_backlight_device_register(dev, dev_name(dev),
							      dev, dsi,
							      &nt37701a_bl_ops,
							      &props);
	if (IS_ERR(ctx->panel.backlight))
		return dev_err_probe(dev, PTR_ERR(ctx->panel.backlight),
				     "failed to create backlight\n");

	ret = devm_drm_panel_add(dev, &ctx->panel);
	if (ret)
		return ret;

	ret = devm_mipi_dsi_attach(dev, dsi);
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to attach to DSI host\n");

	guard(mutex)(&nt37701a_panel_lock);
	nt37701a_panel = ctx;

	return 0;
}

static void nt37701a_remove(struct mipi_dsi_device *dsi)
{
	guard(mutex)(&nt37701a_panel_lock);
	nt37701a_panel = NULL;
}

static const struct of_device_id nt37701a_of_match[] = {
	{ .compatible = "motorola,hiphi-tianma-nt37701a" },
	{ }
};
MODULE_DEVICE_TABLE(of, nt37701a_of_match);

static struct mipi_dsi_driver nt37701a_driver = {
	.probe = nt37701a_probe,
	.remove = nt37701a_remove,
	.driver = {
		.name = "panel-motorola-hiphi-nt37701a",
		.of_match_table = nt37701a_of_match,
	},
};
module_mipi_dsi_driver(nt37701a_driver);

MODULE_DESCRIPTION("Motorola Edge 30 Pro Tianma NT37701A AMOLED panel");
MODULE_LICENSE("GPL");
