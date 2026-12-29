// SPDX-License-Identifier: GPL-2.0-only
/*
 * camgrab OUT.raw FRAMES ENTITY[:SINK:SOURCE] ... VIDEO
 *
 * Links the named media entities in order, gives every pad the sensor's
 * format, streams from the video node and keeps the last frame. Exposure and
 * gain are turned up or down between frames until the picture is mid-grey.
 * Prints "WIDTH HEIGHT BYTESPERLINE FOURCC" as its last line.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/media.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define MAXE 16
struct ent { char name[64]; int sink, src, id, fd; char node[64]; };

static void die(const char *what, const char *arg)
{
	fprintf(stderr, "FAILED: %s %s: %s\n", what, arg ? arg : "", strerror(errno));
	exit(1);
}

static void node_of(struct media_entity_desc *d, char *out)
{
	char link[64], buf[256];
	int n;

	snprintf(link, sizeof(link), "/sys/dev/char/%u:%u", d->dev.major, d->dev.minor);
	n = readlink(link, buf, sizeof(buf) - 1);
	if (n < 0)
		die("no device node for", d->name);
	buf[n] = 0;
	snprintf(out, 64, "/dev/%.50s", strrchr(buf, '/') + 1);
}

static int find(int m, struct ent *e)
{
	struct media_entity_desc d = { .id = MEDIA_ENT_ID_FLAG_NEXT };

	while (!ioctl(m, MEDIA_IOC_ENUM_ENTITIES, &d)) {
		size_t l = strlen(e->name);

		/* "s5kjn1*" matches "s5kjn1 20-0056" */
		if (e->name[l - 1] == '*' ? !strncmp(d.name, e->name, l - 1) : !strcmp(d.name, e->name)) {
			strcpy(e->name, d.name);
			e->id = d.id;
			node_of(&d, e->node);
			return 0;
		}
		d.id |= MEDIA_ENT_ID_FLAG_NEXT;
	}
	return -1;
}

static int ctrl_range(int fd, int id, struct v4l2_queryctrl *q)
{
	memset(q, 0, sizeof(*q));
	q->id = id;
	return ioctl(fd, VIDIOC_QUERYCTRL, q);
}

static void set_ctrl(int fd, int id, long v)
{
	struct v4l2_control c = { .id = id, .value = v };

	if (ioctl(fd, VIDIOC_S_CTRL, &c))
		fprintf(stderr, "control %#x = %ld: %s\n", id, v, strerror(errno));
}

int main(int argc, char **argv)
{
	int m = -1, n = argc - 4, i, v, frames, bright = -1;
	struct ent e[MAXE], vid = { .sink = 0 };
	struct v4l2_subdev_format f = { .which = V4L2_SUBDEV_FORMAT_ACTIVE };
	struct v4l2_format vf = { 0 };
	struct v4l2_requestbuffers rb = { .count = 4, .memory = V4L2_MEMORY_MMAP };
	struct v4l2_capability cap = { 0 };
	struct v4l2_queryctrl qe, qg;
	long expo = 0, gain = 0;
	void *mem[8];
	size_t len[8];
	int type, mp;

	if (n < 1 || n > MAXE)
		return fprintf(stderr, "usage: camgrab OUT FRAMES ENTITY[:SINK:SOURCE]... VIDEO\n"), 2;
	frames = atoi(argv[2]);
	for (i = 0; i < n; i++) {
		e[i].sink = 0, e[i].src = i ? 1 : 0;
		sscanf(argv[3 + i], "%63[^:]:%d:%d", e[i].name, &e[i].sink, &e[i].src);
	}
	snprintf(vid.name, sizeof(vid.name), "%s", argv[argc - 1]);

	for (i = 0; i < 8 && m < 0; i++) {
		char p[32];

		snprintf(p, sizeof(p), "/dev/media%d", i);
		m = open(p, O_RDWR);
		if (m >= 0 && find(m, &vid))
			close(m), m = -1;
	}
	if (m < 0)
		return fprintf(stderr, "FAILED: no media device with \"%s\"\n", vid.name), 1;
	for (i = 0; i < n; i++) {
		if (find(m, &e[i]))
			return fprintf(stderr, "FAILED: no \"%s\" in the media device\n", e[i].name), 1;
		e[i].fd = open(e[i].node, O_RDWR);
		if (e[i].fd < 0)
			die("open", e[i].node);
	}
	for (i = 0; i < n; i++) {
		struct media_link_desc l = {
			.source = { .entity = e[i].id, .index = e[i].src, .flags = MEDIA_PAD_FL_SOURCE },
			.sink = { .entity = i + 1 < n ? e[i + 1].id : vid.id,
				  .index = i + 1 < n ? e[i + 1].sink : 0, .flags = MEDIA_PAD_FL_SINK },
			.flags = MEDIA_LNK_FL_ENABLED,
		};

		/* Immutable links refuse this, the stream start checks them */
		if (ioctl(m, MEDIA_IOC_SETUP_LINK, &l) && errno != EINVAL)
			die("link from", e[i].name);
	}

	f.pad = e[0].src;
	if (ioctl(e[0].fd, VIDIOC_SUBDEV_G_FMT, &f))
		die("sensor format", e[0].name);
	if (getenv("CAMGRAB_CODE")) {	/* for testing with vimc */
		f.format.code = strtol(getenv("CAMGRAB_CODE"), NULL, 0);
		if (ioctl(e[0].fd, VIDIOC_SUBDEV_S_FMT, &f))
			die("set sensor format", e[0].name);
	}
	fprintf(stderr, "%s: %ux%u code %#x\n", e[0].name, f.format.width, f.format.height, f.format.code);
	for (i = 1; i < n; i++) {
		struct v4l2_subdev_format g = f;

		g.pad = e[i].sink;
		if (ioctl(e[i].fd, VIDIOC_SUBDEV_S_FMT, &g))
			die("format of", e[i].name);
		g = f;
		g.pad = e[i].src;
		if (ioctl(e[i].fd, VIDIOC_SUBDEV_S_FMT, &g))
			die("format of", e[i].name);
		if (g.format.width != f.format.width || g.format.code != f.format.code)
			fprintf(stderr, "%s wants %ux%u code %#x\n", e[i].name, g.format.width,
				g.format.height, g.format.code);
	}

	v = open(vid.node, O_RDWR | O_NONBLOCK);
	if (v < 0)
		die("open", vid.node);
	ioctl(v, VIDIOC_QUERYCAP, &cap);
	mp = !!(cap.device_caps & V4L2_CAP_VIDEO_CAPTURE_MPLANE);
	type = mp ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;

	/* The packed 10 bit format of the sensor's colour order */
	vf.type = type;
	if (ioctl(v, VIDIOC_G_FMT, &vf))
		die("get format", vid.node);
	for (i = 0;; i++) {
		struct v4l2_fmtdesc fd = { .index = i, .type = type, .mbus_code = f.format.code };

		if (ioctl(v, VIDIOC_ENUM_FMT, &fd))
			break;
		if (i == 0 || (fd.pixelformat & 0xff) == 'p') {
			if (mp)
				vf.fmt.pix_mp.pixelformat = fd.pixelformat;
			else
				vf.fmt.pix.pixelformat = fd.pixelformat;
			if ((fd.pixelformat & 0xff) == 'p')
				break;
		}
	}
	if (mp) {
		vf.fmt.pix_mp.width = f.format.width, vf.fmt.pix_mp.height = f.format.height;
		vf.fmt.pix_mp.field = V4L2_FIELD_NONE, vf.fmt.pix_mp.num_planes = 1;
		vf.fmt.pix_mp.colorspace = f.format.colorspace;
	} else {
		vf.fmt.pix.width = f.format.width, vf.fmt.pix.height = f.format.height;
		vf.fmt.pix.field = V4L2_FIELD_NONE;
		vf.fmt.pix.colorspace = f.format.colorspace;
	}
	if (ioctl(v, VIDIOC_S_FMT, &vf))
		die("set format", vid.node);

	unsigned int w = mp ? vf.fmt.pix_mp.width : vf.fmt.pix.width;
	unsigned int h = mp ? vf.fmt.pix_mp.height : vf.fmt.pix.height;
	unsigned int bpl = mp ? vf.fmt.pix_mp.plane_fmt[0].bytesperline : vf.fmt.pix.bytesperline;
	unsigned int cc = mp ? vf.fmt.pix_mp.pixelformat : vf.fmt.pix.pixelformat;

	rb.type = type;
	if (ioctl(v, VIDIOC_REQBUFS, &rb) || rb.count < 2 || rb.count > 8)
		die("buffers", vid.node);
	for (i = 0; i < (int)rb.count; i++) {
		struct v4l2_plane pl = { 0 };
		struct v4l2_buffer b = { .type = type, .memory = V4L2_MEMORY_MMAP, .index = i };

		if (mp)
			b.m.planes = &pl, b.length = 1;
		if (ioctl(v, VIDIOC_QUERYBUF, &b))
			die("querybuf", NULL);
		len[i] = mp ? pl.length : b.length;
		mem[i] = mmap(NULL, len[i], PROT_READ, MAP_SHARED, v, mp ? pl.m.mem_offset : b.m.offset);
		if (mem[i] == MAP_FAILED)
			die("mmap", NULL);
		if (ioctl(v, VIDIOC_QBUF, &b))
			die("qbuf", NULL);
	}

	if (!ctrl_range(e[0].fd, V4L2_CID_EXPOSURE, &qe))
		set_ctrl(e[0].fd, V4L2_CID_EXPOSURE, expo = qe.default_value);
	else
		qe.maximum = 0;
	if (!ctrl_range(e[0].fd, V4L2_CID_ANALOGUE_GAIN, &qg))
		set_ctrl(e[0].fd, V4L2_CID_ANALOGUE_GAIN, gain = qg.default_value);
	else
		qg.maximum = 0;
	if (qe.maximum && qg.maximum)
		fprintf(stderr, "exposure %d..%d now %ld, gain %d..%d now %ld\n", qe.minimum,
			qe.maximum, expo, qg.minimum, qg.maximum, gain);

	fprintf(stderr, "starting the stream\n");
	if (ioctl(v, VIDIOC_STREAMON, &type))
		die("start stream", vid.node);
	for (i = 0; i < frames; i++) {
		struct v4l2_plane pl = { 0 };
		struct v4l2_buffer b = { .type = type, .memory = V4L2_MEMORY_MMAP };
		struct pollfd p = { .fd = v, .events = POLLIN };
		unsigned long sum = 0, cnt = 0;
		size_t o;

		if (mp)
			b.m.planes = &pl, b.length = 1;
		if (poll(&p, 1, 4000) <= 0) {
			fprintf(stderr, "FAILED: no picture arrived (frame %d)\n", i);
			ioctl(v, VIDIOC_STREAMOFF, &type);
			return 1;
		}
		if (ioctl(v, VIDIOC_DQBUF, &b))
			die("dqbuf", NULL);
		/* Every fifth byte holds the low bits of the four before it */
		for (o = 0; o < (size_t)bpl * h && o < len[b.index]; o += 5 * 1021)
			sum += ((unsigned char *)mem[b.index])[o], cnt++;
		bright = cnt ? sum / cnt : 0;
		if (i % 6 == 0 || i == frames - 1)
			fprintf(stderr, "frame %2d brightness %3d exposure %ld gain %ld%s\n", i, bright,
				expo, gain, b.flags & V4L2_BUF_FLAG_ERROR ? " ERROR" : "");
		if (i == frames - 1) {
			FILE *out = fopen(argv[1], "wb");

			if (!out || fwrite(mem[b.index], 1, len[b.index], out) != len[b.index] || fclose(out))
				die("write", argv[1]);
			break;
		}
		if (i % 3 == 2 && i < frames - 4 && qe.maximum && (bright < 70 || bright > 120)) {
			/* 16 is black. Exposure first, then gain; the other way round when too bright. */
			double k = 80.0 / (bright > 18 ? bright - 16 : 2);
			double total;

			k = k > 4 ? 4 : k < 0.25 ? 0.25 : k;
			total = (double)expo * (qg.maximum ? gain : 1) * k;
			expo = total / (qg.maximum ? qg.minimum : 1);
			expo = expo > qe.maximum ? qe.maximum : expo < qe.minimum ? qe.minimum : expo;
			set_ctrl(e[0].fd, V4L2_CID_EXPOSURE, expo);
			if (qg.maximum) {
				gain = total / expo;
				gain = gain > qg.maximum ? qg.maximum : gain < qg.minimum ? qg.minimum : gain;
				set_ctrl(e[0].fd, V4L2_CID_ANALOGUE_GAIN, gain);
			}
		}
		if (ioctl(v, VIDIOC_QBUF, &b))
			die("qbuf", NULL);
	}
	if (ioctl(v, VIDIOC_STREAMOFF, &type))
		die("stop stream", NULL);
	printf("%u %u %u %.4s\n", w, h, bpl, (char *)&cc);
	return 0;
}
