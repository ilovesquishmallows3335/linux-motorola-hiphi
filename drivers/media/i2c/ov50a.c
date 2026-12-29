// SPDX-License-Identifier: GPL-2.0-only
/*
 * OmniVision OV50A and OV60A, 50 and 60 megapixel sensors on three C-PHY trios.
 *
 * The register settings are not in here: they are the vendor's and come from
 * the files ov50a.bin and ov60a.bin, made from the phone's own camera
 * configuration:
 *
 *   char magic[8] "OV50A-1\0" or "OV60A-1\0"; le16 number of init registers, number of modes;
 *   for each mode le16 width, height, line length, frame length, registers;
 *   then all the registers, init first, each le16 address and u8 value.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/units.h>
#include <linux/unaligned.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>

#define OV50A_REG_CHIP_ID	CCI_REG16(0x300b)
#define OV50A_REG_STREAM	CCI_REG8(0x0100)
#define OV50A_REG_SW_RESET	0x0103
#define OV50A_REG_EXPOSURE	CCI_REG24(0x3500)
#define OV50A_REG_GAIN		CCI_REG16(0x3508)
#define OV50A_REG_VTS		CCI_REG16(0x380e)

#define OV50A_MCLK		(24 * HZ_PER_MHZ)
#define OV50A_EXPOSURE_MARGIN	32
#define OV50A_BURST		8

static const char * const ov50a_supplies[] = { "avdd", "dvdd", "dovdd" };

struct ov50a_model {
	const char *name, *settings, *magic;
	u32 chip_id;
	u32 code;
	u32 width, height;	/* all pixels, the modes bin 2x2 */
	s64 link_freq;		/* half of a trio's symbol rate */
	u64 pixel_rate;
	u32 sclk;		/* what the line length counts */
};

static const struct ov50a_model ov50a_model = {
	.name = "ov50a", .settings = "ov50a.bin", .magic = "OV50A-1",
	.chip_id = 0x5041, .code = MEDIA_BUS_FMT_SRGGB10_1X10,
	.width = 8192, .height = 6144,
	.link_freq = 1396500000, .pixel_rate = 1915200000, .sclk = 75000000,
};

static const struct ov50a_model ov60a_model = {
	.name = "ov60a", .settings = "ov60a.bin", .magic = "OV60A-1",
	.chip_id = 0x6041, .code = MEDIA_BUS_FMT_SBGGR10_1X10,
	.width = 9152, .height = 6592,
	.link_freq = 498750000, .pixel_rate = 684000000, .sclk = 120000000,
};

struct ov50a_mode {
	u32 width, height, hts, vts;
	const u8 *regs;
	unsigned int num_regs;
};

struct ov50a {
	struct device *dev;
	const struct ov50a_model *model;
	struct regmap *regmap;
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct clk *mclk;
	struct gpio_desc *reset, *standby;
	struct regulator_bulk_data supplies[ARRAY_SIZE(ov50a_supplies)];
	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *exposure, *vblank, *hblank;
	const struct firmware *fw;
	const u8 *init;
	unsigned int num_init, num_modes;
	struct ov50a_mode modes[8];
	const struct ov50a_mode *mode;
};

static inline struct ov50a *to_ov50a(struct v4l2_subdev *sd)
{
	return container_of(sd, struct ov50a, sd);
}

/* Registers in a row go out together, there are thousands of them */
static int ov50a_write_table(struct ov50a *ov50a, const u8 *regs, unsigned int num)
{
	struct i2c_client *client = to_i2c_client(ov50a->dev);
	unsigned int i = 0, n;
	u8 buf[2 + OV50A_BURST];
	int ret;

	while (i < num) {
		u16 addr = get_unaligned_le16(regs + i * 3);

		put_unaligned_be16(addr, buf);
		for (n = 0; n < OV50A_BURST && i + n < num &&
		     get_unaligned_le16(regs + (i + n) * 3) == addr + n; n++)
			buf[2 + n] = regs[(i + n) * 3 + 2];
		if (addr == OV50A_REG_SW_RESET)
			n = 1;

		ret = i2c_master_send(client, buf, 2 + n);
		if (ret != 2 + n) {
			dev_err(ov50a->dev, "write to %#x failed: %d\n", addr, ret);
			return ret < 0 ? ret : -EIO;
		}
		if (addr == OV50A_REG_SW_RESET)
			usleep_range(10000, 11000);
		i += n;
	}

	return 0;
}

static int ov50a_load_settings(struct ov50a *ov50a)
{
	const u8 *p, *end;
	unsigned int i;
	int ret;

	ret = request_firmware(&ov50a->fw, ov50a->model->settings, ov50a->dev);
	if (ret)
		return dev_err_probe(ov50a->dev, ret, "no register settings\n");

	p = ov50a->fw->data;
	end = p + ov50a->fw->size;
	ret = -EINVAL;
	if (ov50a->fw->size < 12 || memcmp(p, ov50a->model->magic, 8))
		goto bad;
	ov50a->num_init = get_unaligned_le16(p + 8);
	ov50a->num_modes = get_unaligned_le16(p + 10);
	p += 12;
	if (!ov50a->num_modes || ov50a->num_modes > ARRAY_SIZE(ov50a->modes) ||
	    end - p < ov50a->num_modes * 10)
		goto bad;
	for (i = 0; i < ov50a->num_modes; i++, p += 10) {
		struct ov50a_mode *mode = &ov50a->modes[i];

		mode->width = get_unaligned_le16(p);
		mode->height = get_unaligned_le16(p + 2);
		mode->hts = get_unaligned_le16(p + 4);
		mode->vts = get_unaligned_le16(p + 6);
		mode->num_regs = get_unaligned_le16(p + 8);
		if (!mode->width || !mode->height || !mode->hts || mode->vts <= mode->height)
			goto bad;
	}
	if (end - p < ov50a->num_init * 3)
		goto bad;
	ov50a->init = p;
	p += ov50a->num_init * 3;
	for (i = 0; i < ov50a->num_modes; i++) {
		if (end - p < ov50a->modes[i].num_regs * 3)
			goto bad;
		ov50a->modes[i].regs = p;
		p += ov50a->modes[i].num_regs * 3;
	}
	ov50a->mode = &ov50a->modes[0];

	return 0;

bad:
	release_firmware(ov50a->fw);
	return dev_err_probe(ov50a->dev, ret, "bad register settings\n");
}

/* A line in units of the pixel rate, less the picture */
static u32 ov50a_hblank(const struct ov50a *ov50a, const struct ov50a_mode *mode)
{
	return (u32)div_u64(mode->hts * ov50a->model->pixel_rate, ov50a->model->sclk) - mode->width;
}

static int ov50a_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct ov50a *ov50a = container_of(ctrl->handler, struct ov50a, ctrls);
	int ret = 0;

	if (ctrl->id == V4L2_CID_VBLANK) {
		int max = ov50a->mode->height + ctrl->val - OV50A_EXPOSURE_MARGIN;

		__v4l2_ctrl_modify_range(ov50a->exposure, ov50a->exposure->minimum, max, 1,
					 min(ov50a->exposure->default_value, max));
	}

	if (!pm_runtime_get_if_active(ov50a->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		ret = cci_write(ov50a->regmap, OV50A_REG_EXPOSURE, ctrl->val, NULL);
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		ret = cci_write(ov50a->regmap, OV50A_REG_GAIN, ctrl->val, NULL);
		break;
	case V4L2_CID_VBLANK:
		ret = cci_write(ov50a->regmap, OV50A_REG_VTS,
				ov50a->mode->height + ctrl->val, NULL);
		break;
	}
	pm_runtime_put(ov50a->dev);

	return ret;
}

static const struct v4l2_ctrl_ops ov50a_ctrl_ops = {
	.s_ctrl = ov50a_set_ctrl,
};

static int ov50a_init_controls(struct ov50a *ov50a)
{
	struct v4l2_ctrl_handler *h = &ov50a->ctrls;
	const struct ov50a_mode *mode = ov50a->mode;
	struct v4l2_fwnode_device_properties props;
	struct v4l2_ctrl *ctrl;
	u32 vblank = mode->vts - mode->height, hblank = ov50a_hblank(ov50a, mode);
	int ret;

	v4l2_ctrl_handler_init(h, 8);
	ctrl = v4l2_ctrl_new_int_menu(h, &ov50a_ctrl_ops, V4L2_CID_LINK_FREQ, 0, 0,
				      &ov50a->model->link_freq);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	v4l2_ctrl_new_std(h, &ov50a_ctrl_ops, V4L2_CID_PIXEL_RATE,
			  ov50a->model->pixel_rate, ov50a->model->pixel_rate, 1,
			  ov50a->model->pixel_rate);
	ov50a->hblank = v4l2_ctrl_new_std(h, &ov50a_ctrl_ops, V4L2_CID_HBLANK, hblank, hblank,
					  1, hblank);
	if (ov50a->hblank)
		ov50a->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	ov50a->vblank = v4l2_ctrl_new_std(h, &ov50a_ctrl_ops, V4L2_CID_VBLANK, vblank,
					  0xfff0 - mode->height, 1, vblank);
	ov50a->exposure = v4l2_ctrl_new_std(h, &ov50a_ctrl_ops, V4L2_CID_EXPOSURE, 8,
					    mode->vts - OV50A_EXPOSURE_MARGIN, 1,
					    mode->vts / 2);
	/* 1x to 15.9x in 1/256 */
	v4l2_ctrl_new_std(h, &ov50a_ctrl_ops, V4L2_CID_ANALOGUE_GAIN, 256, 4080, 1, 256);

	ret = v4l2_fwnode_device_parse(ov50a->dev, &props);
	if (!ret)
		ret = v4l2_ctrl_new_fwnode_properties(h, &ov50a_ctrl_ops, &props);
	if (!ret)
		ret = h->error;
	if (ret)
		v4l2_ctrl_handler_free(h);
	ov50a->sd.ctrl_handler = h;

	return ret;
}

static int ov50a_enable_streams(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
				u32 pad, u64 streams_mask)
{
	struct ov50a *ov50a = to_ov50a(sd);
	int ret;

	ret = pm_runtime_resume_and_get(ov50a->dev);
	if (ret)
		return ret;

	ret = ov50a_write_table(ov50a, ov50a->init, ov50a->num_init);
	if (!ret)
		ret = ov50a_write_table(ov50a, ov50a->mode->regs, ov50a->mode->num_regs);
	if (!ret)
		ret = __v4l2_ctrl_handler_setup(&ov50a->ctrls);
	if (!ret)
		ret = cci_write(ov50a->regmap, OV50A_REG_STREAM, 1, NULL);
	if (ret) {
		dev_err(ov50a->dev, "failed to start: %d\n", ret);
		pm_runtime_put(ov50a->dev);
	}

	return ret;
}

static int ov50a_disable_streams(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
				 u32 pad, u64 streams_mask)
{
	struct ov50a *ov50a = to_ov50a(sd);
	int ret = cci_write(ov50a->regmap, OV50A_REG_STREAM, 0, NULL);

	pm_runtime_put(ov50a->dev);

	return ret;
}

static void ov50a_fill_format(const struct ov50a *ov50a, const struct ov50a_mode *mode,
			      struct v4l2_mbus_framefmt *fmt)
{
	fmt->code = ov50a->model->code;
	fmt->width = mode->width;
	fmt->height = mode->height;
	fmt->field = V4L2_FIELD_NONE;
	fmt->colorspace = V4L2_COLORSPACE_SRGB;
	fmt->ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	fmt->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->xfer_func = V4L2_XFER_FUNC_NONE;
}

static int ov50a_set_format(struct v4l2_subdev *sd, const struct v4l2_subdev_client_info *ci,
			    struct v4l2_subdev_state *state, struct v4l2_subdev_format *fmt)
{
	struct ov50a *ov50a = to_ov50a(sd);
	const struct ov50a_mode *mode;
	u32 hblank, vblank;

	mode = v4l2_find_nearest_size(ov50a->modes, ov50a->num_modes, width, height,
				      fmt->format.width, fmt->format.height);
	ov50a_fill_format(ov50a, mode, &fmt->format);
	*v4l2_subdev_state_get_format(state, 0) = fmt->format;
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY || mode == ov50a->mode)
		return 0;

	ov50a->mode = mode;
	hblank = ov50a_hblank(ov50a, mode);
	vblank = mode->vts - mode->height;
	__v4l2_ctrl_modify_range(ov50a->hblank, hblank, hblank, 1, hblank);
	__v4l2_ctrl_modify_range(ov50a->vblank, vblank, 0xfff0 - mode->height, 1, vblank);
	__v4l2_ctrl_s_ctrl(ov50a->vblank, vblank);

	return 0;
}

static int ov50a_enum_mbus_code(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
				struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index)
		return -EINVAL;
	code->code = to_ov50a(sd)->model->code;

	return 0;
}

static int ov50a_enum_frame_size(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
				 struct v4l2_subdev_frame_size_enum *fse)
{
	struct ov50a *ov50a = to_ov50a(sd);

	if (fse->index >= ov50a->num_modes || fse->code != ov50a->model->code)
		return -EINVAL;
	fse->min_width = fse->max_width = ov50a->modes[fse->index].width;
	fse->min_height = fse->max_height = ov50a->modes[fse->index].height;

	return 0;
}

static int ov50a_get_selection(struct v4l2_subdev *sd, const struct v4l2_subdev_client_info *ci,
			       struct v4l2_subdev_state *state, struct v4l2_subdev_selection *sel)
{
	switch (sel->target) {
	case V4L2_SEL_TGT_NATIVE_SIZE:
	case V4L2_SEL_TGT_CROP:
	case V4L2_SEL_TGT_CROP_DEFAULT:
	case V4L2_SEL_TGT_CROP_BOUNDS:
		sel->r.left = 0;
		sel->r.top = 0;
		sel->r.width = to_ov50a(sd)->model->width;
		sel->r.height = to_ov50a(sd)->model->height;
		return 0;
	}

	return -EINVAL;
}

static int ov50a_init_state(struct v4l2_subdev *sd, struct v4l2_subdev_state *state)
{
	struct ov50a *ov50a = to_ov50a(sd);

	ov50a_fill_format(ov50a, &ov50a->modes[0], v4l2_subdev_state_get_format(state, 0));

	return 0;
}

static const struct v4l2_subdev_video_ops ov50a_video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};

static const struct v4l2_subdev_pad_ops ov50a_pad_ops = {
	.set_fmt = ov50a_set_format,
	.get_fmt = v4l2_subdev_get_fmt,
	.get_selection = ov50a_get_selection,
	.enum_mbus_code = ov50a_enum_mbus_code,
	.enum_frame_size = ov50a_enum_frame_size,
	.enable_streams = ov50a_enable_streams,
	.disable_streams = ov50a_disable_streams,
};

static const struct v4l2_subdev_ops ov50a_subdev_ops = {
	.video = &ov50a_video_ops,
	.pad = &ov50a_pad_ops,
};

static const struct v4l2_subdev_internal_ops ov50a_internal_ops = {
	.init_state = ov50a_init_state,
};

static const struct media_entity_operations ov50a_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static int ov50a_power_on(struct device *dev)
{
	struct ov50a *ov50a = to_ov50a(dev_get_drvdata(dev));
	int i, ret;

	ret = clk_prepare_enable(ov50a->mclk);
	if (ret)
		return ret;
	gpiod_set_value_cansleep(ov50a->standby, 1);
	gpiod_set_value_cansleep(ov50a->reset, 1);
	for (i = 0; i < ARRAY_SIZE(ov50a_supplies); i++) {
		ret = regulator_enable(ov50a->supplies[i].consumer);
		if (ret) {
			dev_err(dev, "no %s: %d\n", ov50a_supplies[i], ret);
			while (i--)
				regulator_disable(ov50a->supplies[i].consumer);
			clk_disable_unprepare(ov50a->mclk);
			return ret;
		}
		usleep_range(1000, 1500);
	}
	gpiod_set_value_cansleep(ov50a->standby, 0);
	usleep_range(1000, 1500);
	gpiod_set_value_cansleep(ov50a->reset, 0);
	usleep_range(8000, 9000);

	return 0;
}

static int ov50a_power_off(struct device *dev)
{
	struct ov50a *ov50a = to_ov50a(dev_get_drvdata(dev));
	int i;

	gpiod_set_value_cansleep(ov50a->standby, 1);
	gpiod_set_value_cansleep(ov50a->reset, 1);
	for (i = ARRAY_SIZE(ov50a_supplies) - 1; i >= 0; i--)
		regulator_disable(ov50a->supplies[i].consumer);
	clk_disable_unprepare(ov50a->mclk);

	return 0;
}

static int ov50a_check_endpoint(struct device *dev)
{
	struct v4l2_fwnode_endpoint ep = { .bus_type = V4L2_MBUS_CSI2_CPHY };
	struct fwnode_handle *node = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	int ret;

	if (!node)
		return -EPROBE_DEFER;
	ret = v4l2_fwnode_endpoint_parse(node, &ep);
	fwnode_handle_put(node);
	if (!ret && ep.bus.mipi_csi2.num_data_lanes != 3)
		ret = -EINVAL;

	return ret;
}

static int ov50a_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct ov50a *ov50a;
	u64 id = 0;
	int i, ret;

	ov50a = devm_kzalloc_obj(dev, *ov50a);
	if (!ov50a)
		return -ENOMEM;
	ov50a->dev = dev;
	ov50a->model = device_get_match_data(dev);
	if (!ov50a->model)
		return -ENODEV;
	v4l2_i2c_subdev_init(&ov50a->sd, client, &ov50a_subdev_ops);
	v4l2_i2c_subdev_set_name(&ov50a->sd, client, ov50a->model->name, NULL);

	ret = ov50a_check_endpoint(dev);
	if (ret)
		return dev_err_probe(dev, ret, "needs three C-PHY trios\n");
	ov50a->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(ov50a->regmap))
		return PTR_ERR(ov50a->regmap);
	ov50a->mclk = devm_v4l2_sensor_clk_get(dev, NULL);
	if (IS_ERR(ov50a->mclk))
		return dev_err_probe(dev, PTR_ERR(ov50a->mclk), "no clock\n");
	if (clk_get_rate(ov50a->mclk) != OV50A_MCLK)
		return dev_err_probe(dev, -EINVAL, "clock is not 24 MHz\n");
	ov50a->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ov50a->reset))
		return dev_err_probe(dev, PTR_ERR(ov50a->reset), "no reset pin\n");
	ov50a->standby = devm_gpiod_get_optional(dev, "standby", GPIOD_OUT_HIGH);
	if (IS_ERR(ov50a->standby))
		return dev_err_probe(dev, PTR_ERR(ov50a->standby), "no standby pin\n");
	for (i = 0; i < ARRAY_SIZE(ov50a_supplies); i++)
		ov50a->supplies[i].supply = ov50a_supplies[i];
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(ov50a_supplies), ov50a->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "no supplies\n");

	ret = ov50a_load_settings(ov50a);
	if (ret)
		return ret;

	ret = ov50a_power_on(dev);
	if (ret)
		goto free_settings;
	ret = cci_read(ov50a->regmap, OV50A_REG_CHIP_ID, &id, NULL);
	if (!ret && id != ov50a->model->chip_id)
		ret = -ENODEV;
	if (ret) {
		dev_err_probe(dev, ret, "no %s, id %#llx\n", ov50a->model->name, id);
		goto power_off;
	}
	dev_info(dev, "%s found, %u + %u registers, %u modes\n", ov50a->model->name,
		 ov50a->num_init,
		 ov50a->mode->num_regs, ov50a->num_modes);

	ret = ov50a_init_controls(ov50a);
	if (ret)
		goto power_off;
	ov50a->sd.state_lock = ov50a->ctrls.lock;
	ov50a->sd.internal_ops = &ov50a_internal_ops;
	ov50a->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	ov50a->sd.entity.ops = &ov50a_entity_ops;
	ov50a->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	ov50a->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&ov50a->sd.entity, 1, &ov50a->pad);
	if (ret)
		goto free_ctrls;
	ret = v4l2_subdev_init_finalize(&ov50a->sd);
	if (ret)
		goto entity_cleanup;

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);
	ret = v4l2_async_register_subdev_sensor(&ov50a->sd);
	if (ret)
		goto rpm_disable;
	pm_runtime_idle(dev);

	return 0;

rpm_disable:
	pm_runtime_disable(dev);
	pm_runtime_set_suspended(dev);
	v4l2_subdev_cleanup(&ov50a->sd);
entity_cleanup:
	media_entity_cleanup(&ov50a->sd.entity);
free_ctrls:
	v4l2_ctrl_handler_free(&ov50a->ctrls);
power_off:
	ov50a_power_off(dev);
free_settings:
	release_firmware(ov50a->fw);

	return ret;
}

static void ov50a_remove(struct i2c_client *client)
{
	struct ov50a *ov50a = to_ov50a(i2c_get_clientdata(client));

	v4l2_async_unregister_subdev(&ov50a->sd);
	v4l2_subdev_cleanup(&ov50a->sd);
	media_entity_cleanup(&ov50a->sd.entity);
	v4l2_ctrl_handler_free(&ov50a->ctrls);
	pm_runtime_disable(ov50a->dev);
	if (!pm_runtime_status_suspended(ov50a->dev))
		ov50a_power_off(ov50a->dev);
	pm_runtime_set_suspended(ov50a->dev);
	release_firmware(ov50a->fw);
}

static const struct dev_pm_ops ov50a_pm_ops = {
	SET_RUNTIME_PM_OPS(ov50a_power_off, ov50a_power_on, NULL)
};

static const struct of_device_id ov50a_of_match[] = {
	{ .compatible = "ovti,ov50a", .data = &ov50a_model },
	{ .compatible = "ovti,ov60a", .data = &ov60a_model },
	{ }
};
MODULE_DEVICE_TABLE(of, ov50a_of_match);

static struct i2c_driver ov50a_driver = {
	.driver = {
		.name = "ov50a",
		.pm = &ov50a_pm_ops,
		.of_match_table = ov50a_of_match,
	},
	.probe = ov50a_probe,
	.remove = ov50a_remove,
};
module_i2c_driver(ov50a_driver);

MODULE_DESCRIPTION("OmniVision OV50A and OV60A sensor driver");
MODULE_FIRMWARE("ov60a.bin");
MODULE_FIRMWARE("ov50a.bin");
MODULE_LICENSE("GPL");
