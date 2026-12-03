/*
 * ohmydwl-share-picker: GTK4 screen & window share picker with live previews
 * for xdg-desktop-portal-wlr (chooser_type = dmenu).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <gtk/gtk.h>
#include <wayland-client.h>

#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"

#define MAX_THUMB_W 320
#define MAX_THUMB_H 180
#define CAPTURE_TIMEOUT_MS 450
#define TOTAL_CAPTURE_BUDGET_MS 1500

typedef enum {
	ITEM_MONITOR,
	ITEM_WINDOW,
	ITEM_OTHER,
} ItemKind;

typedef struct {
	ItemKind kind;
	char *raw;      /* exact stdin line to print on selection */
	char *key;      /* output name (Monitor) or toplevel identifier (Window) */
	char *title;    /* display title */
	char *subtitle; /* display subtitle (app_id or monitor description) */
	uint8_t *rgba;  /* downscaled R8G8B8A8 thumbnail */
	int thumb_w;
	int thumb_h;
} PickerItem;

typedef struct {
	struct wl_list link;
	struct wl_output *wl_output;
	uint32_t global_name;
	char *name;
	char *description;
} OutputInfo;

typedef struct {
	struct wl_list link;
	struct ext_foreign_toplevel_handle_v1 *handle;
	char *identifier;
	char *title;
	char *app_id;
	bool closed;
} ToplevelInfo;

typedef struct {
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_shm *shm;
	struct ext_foreign_toplevel_list_v1 *toplevel_list;
	struct ext_output_image_capture_source_manager_v1 *output_src_mgr;
	struct ext_foreign_toplevel_image_capture_source_manager_v1 *toplevel_src_mgr;
	struct ext_image_copy_capture_manager_v1 *capture_mgr;
	struct wl_list outputs;
	struct wl_list toplevels;
} WaylandState;

typedef struct {
	PickerItem *item;
	struct ext_image_capture_source_v1 *source;
	struct ext_image_copy_capture_session_v1 *session;
	struct ext_image_copy_capture_frame_v1 *frame;
	struct wl_shm_pool *pool;
	struct wl_buffer *buffer;
	void *mapped;
	size_t buf_size;
	uint32_t stride;
	int fd;
	uint32_t width;
	uint32_t height;
	uint32_t shm_format;
	bool has_format;
	bool constraints_done;
	bool stopped;
	bool ready;
	bool failed;
} CaptureJob;

typedef struct {
	PickerItem *items;
	size_t count;
	int selected_index;
} AppState;

static char *
xstrdup(const char *s)
{
	char *dup;
	if (!s)
		return NULL;
	dup = strdup(s);
	return dup;
}

static long long
now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

/* ---- Wayland output & toplevel discovery ---- */

static void
output_geometry(void *data, struct wl_output *out, int32_t x, int32_t y,
		int32_t pw, int32_t ph, int32_t subpixel, const char *make,
		const char *model, int32_t transform)
{
	(void)data; (void)out; (void)x; (void)y; (void)pw; (void)ph;
	(void)subpixel; (void)make; (void)model; (void)transform;
}

static void
output_mode(void *data, struct wl_output *out, uint32_t flags,
		int32_t width, int32_t height, int32_t refresh)
{
	(void)data; (void)out; (void)flags; (void)width; (void)height; (void)refresh;
}

static void
output_done(void *data, struct wl_output *out)
{
	(void)data; (void)out;
}

static void
output_scale(void *data, struct wl_output *out, int32_t factor)
{
	(void)data; (void)out; (void)factor;
}

static void
output_name(void *data, struct wl_output *out, const char *name)
{
	OutputInfo *info = data;
	(void)out;
	free(info->name);
	info->name = xstrdup(name);
}

static void
output_description(void *data, struct wl_output *out, const char *desc)
{
	OutputInfo *info = data;
	(void)out;
	free(info->description);
	info->description = xstrdup(desc);
}

static const struct wl_output_listener output_listener = {
	.geometry = output_geometry,
	.mode = output_mode,
	.done = output_done,
	.scale = output_scale,
	.name = output_name,
	.description = output_description,
};

static void
toplevel_closed(void *data, struct ext_foreign_toplevel_handle_v1 *handle)
{
	ToplevelInfo *info = data;
	(void)handle;
	info->closed = true;
}

static void
toplevel_done(void *data, struct ext_foreign_toplevel_handle_v1 *handle)
{
	(void)data; (void)handle;
}

static void
toplevel_title(void *data, struct ext_foreign_toplevel_handle_v1 *handle,
		const char *title)
{
	ToplevelInfo *info = data;
	(void)handle;
	free(info->title);
	info->title = xstrdup(title);
}

static void
toplevel_app_id(void *data, struct ext_foreign_toplevel_handle_v1 *handle,
		const char *app_id)
{
	ToplevelInfo *info = data;
	(void)handle;
	free(info->app_id);
	info->app_id = xstrdup(app_id);
}

static void
toplevel_identifier(void *data, struct ext_foreign_toplevel_handle_v1 *handle,
		const char *identifier)
{
	ToplevelInfo *info = data;
	(void)handle;
	free(info->identifier);
	info->identifier = xstrdup(identifier);
}

static const struct ext_foreign_toplevel_handle_v1_listener toplevel_handle_listener = {
	.closed = toplevel_closed,
	.done = toplevel_done,
	.title = toplevel_title,
	.app_id = toplevel_app_id,
	.identifier = toplevel_identifier,
};

static void
toplevel_list_toplevel(void *data, struct ext_foreign_toplevel_list_v1 *list,
		struct ext_foreign_toplevel_handle_v1 *handle)
{
	WaylandState *ws = data;
	ToplevelInfo *info;
	(void)list;

	info = calloc(1, sizeof(*info));
	if (!info)
		return;
	info->handle = handle;
	wl_list_insert(&ws->toplevels, &info->link);
	ext_foreign_toplevel_handle_v1_add_listener(handle, &toplevel_handle_listener, info);
}

static void
toplevel_list_finished(void *data, struct ext_foreign_toplevel_list_v1 *list)
{
	(void)data; (void)list;
}

static const struct ext_foreign_toplevel_list_v1_listener toplevel_list_listener = {
	.toplevel = toplevel_list_toplevel,
	.finished = toplevel_list_finished,
};

static void
registry_global(void *data, struct wl_registry *reg, uint32_t name,
		const char *interface, uint32_t version)
{
	WaylandState *ws = data;

	if (strcmp(interface, wl_shm_interface.name) == 0) {
		ws->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
	} else if (strcmp(interface, wl_output_interface.name) == 0) {
		OutputInfo *info = calloc(1, sizeof(*info));
		if (!info)
			return;
		info->global_name = name;
		info->wl_output = wl_registry_bind(reg, name, &wl_output_interface,
				version >= 4 ? 4 : version);
		wl_output_add_listener(info->wl_output, &output_listener, info);
		wl_list_insert(&ws->outputs, &info->link);
	} else if (strcmp(interface, ext_foreign_toplevel_list_v1_interface.name) == 0) {
		ws->toplevel_list = wl_registry_bind(reg, name,
				&ext_foreign_toplevel_list_v1_interface, 1);
		ext_foreign_toplevel_list_v1_add_listener(ws->toplevel_list,
				&toplevel_list_listener, ws);
	} else if (strcmp(interface, ext_output_image_capture_source_manager_v1_interface.name) == 0) {
		ws->output_src_mgr = wl_registry_bind(reg, name,
				&ext_output_image_capture_source_manager_v1_interface, 1);
	} else if (strcmp(interface, ext_foreign_toplevel_image_capture_source_manager_v1_interface.name) == 0) {
		ws->toplevel_src_mgr = wl_registry_bind(reg, name,
				&ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1);
	} else if (strcmp(interface, ext_image_copy_capture_manager_v1_interface.name) == 0) {
		ws->capture_mgr = wl_registry_bind(reg, name,
				&ext_image_copy_capture_manager_v1_interface, 1);
	}
}

static void
registry_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{
	(void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener registry_listener = {
	.global = registry_global,
	.global_remove = registry_global_remove,
};

/* ---- ext-image-copy-capture-v1 single-frame capture ---- */

static bool
shm_format_layout(uint32_t fmt, uint32_t *bpp, int *r_off, int *g_off, int *b_off)
{
	switch (fmt) {
	case WL_SHM_FORMAT_ARGB8888:
	case WL_SHM_FORMAT_XRGB8888:
		*bpp = 4; *r_off = 2; *g_off = 1; *b_off = 0;
		return true;
	case WL_SHM_FORMAT_ABGR8888:
	case WL_SHM_FORMAT_XBGR8888:
		*bpp = 4; *r_off = 0; *g_off = 1; *b_off = 2;
		return true;
	case WL_SHM_FORMAT_BGRA8888:
	case WL_SHM_FORMAT_BGRX8888:
		*bpp = 4; *r_off = 1; *g_off = 2; *b_off = 3;
		return true;
	case WL_SHM_FORMAT_RGBA8888:
	case WL_SHM_FORMAT_RGBX8888:
		*bpp = 4; *r_off = 3; *g_off = 2; *b_off = 1;
		return true;
	case WL_SHM_FORMAT_BGR888:
		*bpp = 3; *r_off = 0; *g_off = 1; *b_off = 2;
		return true;
	case WL_SHM_FORMAT_RGB888:
		*bpp = 3; *r_off = 2; *g_off = 1; *b_off = 0;
		return true;
	default:
		return false;
	}
}

static void
session_buffer_size(void *data, struct ext_image_copy_capture_session_v1 *s,
		uint32_t width, uint32_t height)
{
	CaptureJob *job = data;
	(void)s;
	job->width = width;
	job->height = height;
}

static void
session_shm_format(void *data, struct ext_image_copy_capture_session_v1 *s,
		uint32_t format)
{
	CaptureJob *job = data;
	uint32_t bpp;
	int r, g, b;
	(void)s;
	if (!shm_format_layout(format, &bpp, &r, &g, &b))
		return;
	if (!job->has_format || format == WL_SHM_FORMAT_XRGB8888
			|| format == WL_SHM_FORMAT_ARGB8888) {
		job->shm_format = format;
		job->has_format = true;
	}
}

static void
session_dmabuf_device(void *data, struct ext_image_copy_capture_session_v1 *s,
		struct wl_array *device)
{
	(void)data; (void)s; (void)device;
}

static void
session_dmabuf_format(void *data, struct ext_image_copy_capture_session_v1 *s,
		uint32_t format, struct wl_array *modifiers)
{
	(void)data; (void)s; (void)format; (void)modifiers;
}

static void
session_done(void *data, struct ext_image_copy_capture_session_v1 *s)
{
	CaptureJob *job = data;
	(void)s;
	job->constraints_done = true;
}

static void
session_stopped(void *data, struct ext_image_copy_capture_session_v1 *s)
{
	CaptureJob *job = data;
	(void)s;
	job->stopped = true;
}

static const struct ext_image_copy_capture_session_v1_listener session_listener = {
	.buffer_size = session_buffer_size,
	.shm_format = session_shm_format,
	.dmabuf_device = session_dmabuf_device,
	.dmabuf_format = session_dmabuf_format,
	.done = session_done,
	.stopped = session_stopped,
};

static void
frame_transform(void *data, struct ext_image_copy_capture_frame_v1 *f,
		uint32_t transform)
{
	(void)data; (void)f; (void)transform;
}

static void
frame_damage(void *data, struct ext_image_copy_capture_frame_v1 *f,
		int32_t x, int32_t y, int32_t w, int32_t h)
{
	(void)data; (void)f; (void)x; (void)y; (void)w; (void)h;
}

static void
frame_presentation_time(void *data, struct ext_image_copy_capture_frame_v1 *f,
		uint32_t sec_hi, uint32_t sec_lo, uint32_t nsec)
{
	(void)data; (void)f; (void)sec_hi; (void)sec_lo; (void)nsec;
}

static void
frame_ready(void *data, struct ext_image_copy_capture_frame_v1 *f)
{
	CaptureJob *job = data;
	(void)f;
	job->ready = true;
}

static void
frame_failed(void *data, struct ext_image_copy_capture_frame_v1 *f,
		uint32_t reason)
{
	CaptureJob *job = data;
	(void)f; (void)reason;
	job->failed = true;
}

static const struct ext_image_copy_capture_frame_v1_listener frame_listener = {
	.transform = frame_transform,
	.damage = frame_damage,
	.presentation_time = frame_presentation_time,
	.ready = frame_ready,
	.failed = frame_failed,
};

static bool
all_jobs_constraints_ready(const CaptureJob *jobs, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++) {
		if (jobs[i].session && !jobs[i].constraints_done && !jobs[i].stopped)
			return false;
	}
	return true;
}

static bool
all_jobs_frames_done(const CaptureJob *jobs, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++) {
		if (jobs[i].frame && !jobs[i].ready && !jobs[i].failed && !jobs[i].stopped)
			return false;
	}
	return true;
}

static void
wait_jobs(struct wl_display *dpy, const CaptureJob *jobs, size_t n,
		bool (*pred)(const CaptureJob *, size_t), int timeout_ms)
{
	long long deadline = now_ms() + timeout_ms;
	int fd = wl_display_get_fd(dpy);

	while (!pred(jobs, n)) {
		long long rem;
		struct pollfd pfd;
		int ret;

		while (wl_display_prepare_read(dpy) != 0) {
			if (wl_display_dispatch_pending(dpy) < 0)
				return;
			if (pred(jobs, n))
				return;
		}
		if (wl_display_flush(dpy) < 0 && errno != EAGAIN) {
			wl_display_cancel_read(dpy);
			return;
		}
		rem = deadline - now_ms();
		if (rem <= 0) {
			wl_display_cancel_read(dpy);
			return;
		}
		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		ret = poll(&pfd, 1, (int)rem);
		if (ret > 0) {
			if (wl_display_read_events(dpy) < 0)
				return;
			if (wl_display_dispatch_pending(dpy) < 0)
				return;
		} else {
			wl_display_cancel_read(dpy);
			if (ret == 0 || errno != EINTR)
				return;
		}
	}
}

static uint8_t *
downscale_to_rgba(const uint8_t *src, uint32_t sw, uint32_t sh, uint32_t stride,
		uint32_t format, int *out_w, int *out_h)
{
	uint32_t bpp;
	int r_off, g_off, b_off;
	uint32_t x0_tbl[MAX_THUMB_W];
	uint32_t x1_tbl[MAX_THUMB_W];
	uint32_t step_x_tbl[MAX_THUMB_W];
	double scale_x = (double)MAX_THUMB_W / (double)sw;
	double scale_y = (double)MAX_THUMB_H / (double)sh;
	double scale = scale_x < scale_y ? scale_x : scale_y;
	int dw, dh, y, x;
	uint8_t *dst;

	if (!shm_format_layout(format, &bpp, &r_off, &g_off, &b_off))
		return NULL;

	if (scale > 1.0)
		scale = 1.0;
	dw = (int)((double)sw * scale);
	dh = (int)((double)sh * scale);
	if (dw < 1) dw = 1;
	if (dh < 1) dh = 1;
	if (dw > MAX_THUMB_W) dw = MAX_THUMB_W;
	if (dh > MAX_THUMB_H) dh = MAX_THUMB_H;

	dst = malloc((size_t)dw * (size_t)dh * 4u);
	if (!dst)
		return NULL;

	for (x = 0; x < dw; x++) {
		uint32_t x0 = (uint32_t)(((uint64_t)x * sw) / (uint64_t)dw);
		uint32_t x1 = (uint32_t)(((uint64_t)(x + 1) * sw) / (uint64_t)dw);
		if (x1 <= x0) x1 = x0 + 1;
		if (x1 > sw) x1 = sw;
		x0_tbl[x] = x0;
		x1_tbl[x] = x1;
		step_x_tbl[x] = (x1 - x0) > 3 ? (x1 - x0) / 3 : 1;
	}

	for (y = 0; y < dh; y++) {
		uint32_t y0 = (uint32_t)(((uint64_t)y * sh) / (uint64_t)dh);
		uint32_t y1 = (uint32_t)(((uint64_t)(y + 1) * sh) / (uint64_t)dh);
		uint32_t step_y;
		uint8_t *dst_row = dst + (size_t)y * (size_t)dw * 4u;

		if (y1 <= y0) y1 = y0 + 1;
		if (y1 > sh) y1 = sh;
		step_y = (y1 - y0) > 3 ? (y1 - y0) / 3 : 1;

		for (x = 0; x < dw; x++) {
			uint32_t x0 = x0_tbl[x], x1 = x1_tbl[x], step_x = step_x_tbl[x];
			uint32_t sy, sx, r = 0, g = 0, b = 0, cnt = 0;
			uint8_t *p = dst_row + (size_t)x * 4u;

			for (sy = y0; sy < y1; sy += step_y) {
				const uint8_t *row = src + (size_t)sy * stride;
				for (sx = x0; sx < x1; sx += step_x) {
					const uint8_t *px = row + (size_t)sx * bpp;
					r += px[r_off];
					g += px[g_off];
					b += px[b_off];
					cnt++;
				}
			}

			p[0] = (uint8_t)(r / cnt);
			p[1] = (uint8_t)(g / cnt);
			p[2] = (uint8_t)(b / cnt);
			p[3] = 255;
		}
	}

	*out_w = dw;
	*out_h = dh;
	return dst;
}

typedef struct {
	struct wl_shm_pool *pool;
	void *mapped;
	size_t cap;
	int fd;
} ShmScratch;

static bool
shm_scratch_ensure(ShmScratch *s, struct wl_shm *shm, size_t need)
{
	int fd;
	void *mapped;
	struct wl_shm_pool *pool;

	if (need == 0 || need > (size_t)INT32_MAX)
		return false;
	if (s->pool && s->cap >= need)
		return true;

	if (s->pool) {
		wl_shm_pool_destroy(s->pool);
		s->pool = NULL;
	}
	if (s->mapped != MAP_FAILED) {
		munmap(s->mapped, s->cap);
		s->mapped = MAP_FAILED;
	}
	if (s->fd >= 0) {
		close(s->fd);
		s->fd = -1;
	}
	s->cap = 0;

	fd = memfd_create("ohmydwl-thumb", MFD_CLOEXEC);
	if (fd < 0 || ftruncate(fd, (off_t)need) < 0) {
		if (fd >= 0)
			close(fd);
		return false;
	}
	mapped = mmap(NULL, need, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (mapped == MAP_FAILED) {
		close(fd);
		return false;
	}
	pool = wl_shm_create_pool(shm, fd, (int32_t)need);
	if (!pool) {
		munmap(mapped, need);
		close(fd);
		return false;
	}
	s->fd = fd;
	s->mapped = mapped;
	s->pool = pool;
	s->cap = need;
	return true;
}

static void
shm_scratch_finish(ShmScratch *s)
{
	if (s->pool) {
		wl_shm_pool_destroy(s->pool);
		s->pool = NULL;
	}
	if (s->mapped != MAP_FAILED) {
		munmap(s->mapped, s->cap);
		s->mapped = MAP_FAILED;
	}
	if (s->fd >= 0) {
		close(s->fd);
		s->fd = -1;
	}
	s->cap = 0;
}

static void
capture_all_thumbnails(PickerItem *items, size_t count)
{
	WaylandState ws = {0};
	CaptureJob *mon_jobs = NULL;
	size_t mon_count = 0;
	ShmScratch scratch = { .mapped = MAP_FAILED, .fd = -1 };
	OutputInfo *out, *out_tmp;
	ToplevelInfo *tl, *tl_tmp;
	long long budget_deadline;
	size_t i;

	wl_list_init(&ws.outputs);
	wl_list_init(&ws.toplevels);

	ws.display = wl_display_connect(NULL);
	if (!ws.display)
		return;

	ws.registry = wl_display_get_registry(ws.display);
	wl_registry_add_listener(ws.registry, &registry_listener, &ws);
	wl_display_roundtrip(ws.display);
	wl_display_roundtrip(ws.display);

	budget_deadline = now_ms() + TOTAL_CAPTURE_BUDGET_MS;

	/* Count monitor items and fill window subtitles from foreign toplevel info */
	for (i = 0; i < count; i++) {
		if (items[i].kind == ITEM_MONITOR) {
			mon_count++;
		} else if (items[i].kind == ITEM_WINDOW && items[i].key && !items[i].subtitle) {
			wl_list_for_each(tl, &ws.toplevels, link) {
				if (!tl->closed && tl->identifier
						&& strcmp(tl->identifier, items[i].key) == 0) {
					if (tl->app_id && tl->app_id[0])
						items[i].subtitle = xstrdup(tl->app_id);
					break;
				}
			}
		}
	}

	/* Phase A: capture monitors in parallel (usually 1-3 outputs waiting on vblank) */
	if (ws.capture_mgr && ws.shm && ws.output_src_mgr && mon_count > 0)
		mon_jobs = calloc(mon_count, sizeof(*mon_jobs));

	if (mon_jobs) {
		size_t m = 0;

		for (i = 0; i < count; i++) {
			if (items[i].kind != ITEM_MONITOR)
				continue;
			mon_jobs[m].item = &items[i];
			mon_jobs[m].mapped = MAP_FAILED;
			mon_jobs[m].fd = -1;

			if (items[i].key) {
				wl_list_for_each(out, &ws.outputs, link) {
					if (out->name && strcmp(out->name, items[i].key) == 0) {
						mon_jobs[m].source = ext_output_image_capture_source_manager_v1_create_source(
								ws.output_src_mgr, out->wl_output);
						break;
					}
				}
			}
			if (mon_jobs[m].source) {
				mon_jobs[m].session = ext_image_copy_capture_manager_v1_create_session(
						ws.capture_mgr, mon_jobs[m].source, 0);
				if (mon_jobs[m].session)
					ext_image_copy_capture_session_v1_add_listener(
							mon_jobs[m].session, &session_listener, &mon_jobs[m]);
			}
			m++;
		}

		wait_jobs(ws.display, mon_jobs, mon_count, all_jobs_constraints_ready, CAPTURE_TIMEOUT_MS);

		for (m = 0; m < mon_count; m++) {
			uint32_t bpp;
			int r_off, g_off, b_off;

			if (!mon_jobs[m].session || !mon_jobs[m].constraints_done || mon_jobs[m].stopped
					|| !mon_jobs[m].has_format || mon_jobs[m].width == 0 || mon_jobs[m].height == 0
					|| mon_jobs[m].width > 16384 || mon_jobs[m].height > 16384)
				continue;
			if (!shm_format_layout(mon_jobs[m].shm_format, &bpp, &r_off, &g_off, &b_off))
				continue;

			mon_jobs[m].stride = (mon_jobs[m].width * bpp + 3u) & ~3u;
			mon_jobs[m].buf_size = (size_t)mon_jobs[m].stride * (size_t)mon_jobs[m].height;
			if (mon_jobs[m].buf_size == 0 || mon_jobs[m].buf_size > (size_t)INT32_MAX)
				continue;

			mon_jobs[m].fd = memfd_create("ohmydwl-thumb", MFD_CLOEXEC);
			if (mon_jobs[m].fd < 0 || ftruncate(mon_jobs[m].fd, (off_t)mon_jobs[m].buf_size) < 0)
				continue;

			mon_jobs[m].mapped = mmap(NULL, mon_jobs[m].buf_size, PROT_READ | PROT_WRITE,
					MAP_SHARED, mon_jobs[m].fd, 0);
			if (mon_jobs[m].mapped == MAP_FAILED)
				continue;

			mon_jobs[m].pool = wl_shm_create_pool(ws.shm, mon_jobs[m].fd, (int32_t)mon_jobs[m].buf_size);
			if (!mon_jobs[m].pool)
				continue;

			mon_jobs[m].buffer = wl_shm_pool_create_buffer(mon_jobs[m].pool, 0,
					(int32_t)mon_jobs[m].width, (int32_t)mon_jobs[m].height,
					(int32_t)mon_jobs[m].stride, mon_jobs[m].shm_format);
			if (!mon_jobs[m].buffer)
				continue;

			mon_jobs[m].frame = ext_image_copy_capture_session_v1_create_frame(mon_jobs[m].session);
			if (!mon_jobs[m].frame)
				continue;
			ext_image_copy_capture_frame_v1_add_listener(
					mon_jobs[m].frame, &frame_listener, &mon_jobs[m]);
			ext_image_copy_capture_frame_v1_attach_buffer(mon_jobs[m].frame, mon_jobs[m].buffer);
			ext_image_copy_capture_frame_v1_damage_buffer(mon_jobs[m].frame, 0, 0,
					(int32_t)mon_jobs[m].width, (int32_t)mon_jobs[m].height);
			ext_image_copy_capture_frame_v1_capture(mon_jobs[m].frame);
		}

		wait_jobs(ws.display, mon_jobs, mon_count, all_jobs_frames_done, CAPTURE_TIMEOUT_MS);

		for (m = 0; m < mon_count; m++) {
			if (mon_jobs[m].ready && !mon_jobs[m].failed && mon_jobs[m].mapped != MAP_FAILED) {
				mon_jobs[m].item->rgba = downscale_to_rgba(
						(const uint8_t *)mon_jobs[m].mapped, mon_jobs[m].width,
						mon_jobs[m].height, mon_jobs[m].stride, mon_jobs[m].shm_format,
						&mon_jobs[m].item->thumb_w, &mon_jobs[m].item->thumb_h);
			}
			if (mon_jobs[m].frame)
				ext_image_copy_capture_frame_v1_destroy(mon_jobs[m].frame);
			if (mon_jobs[m].session)
				ext_image_copy_capture_session_v1_destroy(mon_jobs[m].session);
			if (mon_jobs[m].source)
				ext_image_capture_source_v1_destroy(mon_jobs[m].source);
			if (mon_jobs[m].buffer)
				wl_buffer_destroy(mon_jobs[m].buffer);
			if (mon_jobs[m].pool)
				wl_shm_pool_destroy(mon_jobs[m].pool);
			if (mon_jobs[m].mapped != MAP_FAILED)
				munmap(mon_jobs[m].mapped, mon_jobs[m].buf_size);
			if (mon_jobs[m].fd >= 0)
				close(mon_jobs[m].fd);
		}
		free(mon_jobs);
		wl_display_roundtrip(ws.display);
	}

	/* Phase B: capture windows one at a time using a single reusable SHM buffer so
	 * peak memory stays O(1) in both picker and compositor regardless of window count. */
	if (ws.capture_mgr && ws.shm && ws.toplevel_src_mgr) {
		for (i = 0; i < count; i++) {
			CaptureJob job = { .item = &items[i], .mapped = MAP_FAILED, .fd = -1 };
			long long rem;
			uint32_t bpp;
			int r_off, g_off, b_off;

			if (items[i].kind != ITEM_WINDOW || !items[i].key)
				continue;

			rem = budget_deadline - now_ms();
			if (rem <= 0)
				break;

			wl_list_for_each(tl, &ws.toplevels, link) {
				if (!tl->closed && tl->identifier
						&& strcmp(tl->identifier, items[i].key) == 0) {
					job.source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
							ws.toplevel_src_mgr, tl->handle);
					break;
				}
			}
			if (!job.source)
				continue;

			job.session = ext_image_copy_capture_manager_v1_create_session(
					ws.capture_mgr, job.source, 0);
			if (job.session) {
				int wait_ms = rem < CAPTURE_TIMEOUT_MS ? (int)rem : CAPTURE_TIMEOUT_MS;
				ext_image_copy_capture_session_v1_add_listener(
						job.session, &session_listener, &job);
				wait_jobs(ws.display, &job, 1, all_jobs_constraints_ready, wait_ms);
			}

			if (job.session && job.constraints_done && !job.stopped
					&& job.has_format && job.width > 0 && job.height > 0
					&& job.width <= 16384 && job.height <= 16384
					&& shm_format_layout(job.shm_format, &bpp, &r_off, &g_off, &b_off)) {
				job.stride = (job.width * bpp + 3u) & ~3u;
				job.buf_size = (size_t)job.stride * (size_t)job.height;

				if (shm_scratch_ensure(&scratch, ws.shm, job.buf_size)) {
					job.buffer = wl_shm_pool_create_buffer(scratch.pool, 0,
							(int32_t)job.width, (int32_t)job.height,
							(int32_t)job.stride, job.shm_format);
					if (job.buffer) {
						job.frame = ext_image_copy_capture_session_v1_create_frame(job.session);
						if (job.frame) {
							rem = budget_deadline - now_ms();
							if (rem > 0) {
								int wait_ms = rem < CAPTURE_TIMEOUT_MS ? (int)rem : CAPTURE_TIMEOUT_MS;
								ext_image_copy_capture_frame_v1_add_listener(
										job.frame, &frame_listener, &job);
								ext_image_copy_capture_frame_v1_attach_buffer(job.frame, job.buffer);
								ext_image_copy_capture_frame_v1_damage_buffer(job.frame, 0, 0,
										(int32_t)job.width, (int32_t)job.height);
								ext_image_copy_capture_frame_v1_capture(job.frame);
								wait_jobs(ws.display, &job, 1, all_jobs_frames_done, wait_ms);
							}
						}
					}
				}
			}

			if (job.ready && !job.failed && scratch.mapped != MAP_FAILED) {
				items[i].rgba = downscale_to_rgba(
						(const uint8_t *)scratch.mapped, job.width,
						job.height, job.stride, job.shm_format,
						&items[i].thumb_w, &items[i].thumb_h);
			}

			if (job.frame)
				ext_image_copy_capture_frame_v1_destroy(job.frame);
			if (job.session)
				ext_image_copy_capture_session_v1_destroy(job.session);
			if (job.source)
				ext_image_capture_source_v1_destroy(job.source);
			if (job.buffer)
				wl_buffer_destroy(job.buffer);
			/* Roundtrip so the compositor tears down this window's capture scene
			 * before the next window allocates one. */
			wl_display_roundtrip(ws.display);
		}
		shm_scratch_finish(&scratch);
		wl_display_roundtrip(ws.display);
	}

	wl_list_for_each_safe(tl, tl_tmp, &ws.toplevels, link) {
		ext_foreign_toplevel_handle_v1_destroy(tl->handle);
		wl_list_remove(&tl->link);
		free(tl->identifier);
		free(tl->title);
		free(tl->app_id);
		free(tl);
	}
	wl_list_for_each_safe(out, out_tmp, &ws.outputs, link) {
		wl_output_destroy(out->wl_output);
		wl_list_remove(&out->link);
		free(out->name);
		free(out->description);
		free(out);
	}
	if (ws.toplevel_list)
		ext_foreign_toplevel_list_v1_destroy(ws.toplevel_list);
	if (ws.capture_mgr)
		ext_image_copy_capture_manager_v1_destroy(ws.capture_mgr);
	if (ws.output_src_mgr)
		ext_output_image_capture_source_manager_v1_destroy(ws.output_src_mgr);
	if (ws.toplevel_src_mgr)
		ext_foreign_toplevel_image_capture_source_manager_v1_destroy(ws.toplevel_src_mgr);
	if (ws.shm)
		wl_shm_destroy(ws.shm);
	if (ws.registry)
		wl_registry_destroy(ws.registry);
	wl_display_disconnect(ws.display);
}

/* ---- Stdin parsing ---- */

static bool
parse_item_line(const char *line, PickerItem *item)
{
	memset(item, 0, sizeof(*item));
	item->raw = xstrdup(line);
	if (!item->raw)
		return false;

	if (strncmp(line, "Monitor: ", 9) == 0) {
		const char *p = line + 9;
		const char *sp = strchr(p, ' ');
		item->kind = ITEM_MONITOR;
		if (sp) {
			item->key = strndup(p, (size_t)(sp - p));
			item->title = xstrdup(item->key);
			item->subtitle = xstrdup(sp + 1);
		} else {
			item->key = xstrdup(p);
			item->title = xstrdup(p);
		}
	} else if (strncmp(line, "Window: ", 8) == 0) {
		const char *p = line + 8;
		size_t len = strlen(p);
		const char *lparen = (len > 2 && p[len - 1] == ')') ? strrchr(p, '(') : NULL;

		item->kind = ITEM_WINDOW;
		if (lparen && lparen > p + 1 && lparen[-1] == ' ') {
			size_t id_len = (size_t)((p + len - 1) - (lparen + 1));
			size_t title_len = (size_t)((lparen - 1) - p);
			item->key = strndup(lparen + 1, id_len);
			item->title = strndup(p, title_len);
		} else {
			item->title = xstrdup(p);
		}
	} else {
		item->kind = ITEM_OTHER;
		item->title = xstrdup(line);
	}
	return true;
}

static PickerItem *
read_stdin_items(size_t *out_count)
{
	PickerItem *items = NULL;
	size_t count = 0, cap = 0;
	char *line = NULL;
	size_t line_cap = 0;
	ssize_t nread;

	while ((nread = getline(&line, &line_cap, stdin)) >= 0) {
		while (nread > 0 && (line[nread - 1] == '\n' || line[nread - 1] == '\r'))
			line[--nread] = '\0';
		if (nread == 0)
			continue;
		if (count == cap) {
			size_t new_cap = cap ? cap * 2 : 8;
			PickerItem *tmp = realloc(items, new_cap * sizeof(*items));
			if (!tmp)
				break;
			items = tmp;
			cap = new_cap;
		}
		if (parse_item_line(line, &items[count]))
			count++;
	}
	free(line);
	*out_count = count;
	return items;
}

/* ---- GTK4 UI ---- */

static const char *PICKER_CSS =
	"window {"
	"  background-color: #141416;"
	"  color: #ececef;"
	"}"
	".picker-header {"
	"  padding: 14px 18px 10px 18px;"
	"  border-bottom: 1px solid rgba(255, 255, 255, 0.08);"
	"}"
	".picker-title {"
	"  font-size: 16px;"
	"  font-weight: 700;"
	"}"
	".section-label {"
	"  font-size: 12px;"
	"  font-weight: 700;"
	"  letter-spacing: 0.06em;"
	"  color: #9b9ba6;"
	"  margin: 12px 4px 6px 4px;"
	"}"
	".source-card {"
	"  background-color: #1d1e22;"
	"  border: 1px solid rgba(255, 255, 255, 0.08);"
	"  border-radius: 12px;"
	"  padding: 10px;"
	"  transition: background-color 120ms ease, border-color 120ms ease;"
	"}"
	".source-card:hover, .source-card:focus {"
	"  background-color: #26282e;"
	"  border-color: #7daea3;"
	"}"
	".thumb-frame {"
	"  background-color: #0d0e10;"
	"  border-radius: 8px;"
	"  min-width: 280px;"
	"  min-height: 158px;"
	"}"
	".card-title {"
	"  font-size: 13px;"
	"  font-weight: 600;"
	"  margin-top: 8px;"
	"}"
	".card-subtitle {"
	"  font-size: 11px;"
	"  color: #9b9ba6;"
	"}"
	".cancel-btn {"
	"  background-color: #26282e;"
	"  border: 1px solid rgba(255, 255, 255, 0.1);"
	"  border-radius: 8px;"
	"  padding: 6px 14px;"
	"  color: #ececef;"
	"}"
	".cancel-btn:hover {"
	"  background-color: #32353d;"
	"}";

static void
on_card_clicked(GtkButton *btn, gpointer user_data)
{
	AppState *state = user_data;
	int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "item-index"));
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(btn));

	state->selected_index = idx;
	if (GTK_IS_WINDOW(root))
		gtk_window_close(GTK_WINDOW(root));
}

static void
on_cancel_clicked(GtkButton *btn, gpointer user_data)
{
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(btn));
	(void)user_data;
	if (GTK_IS_WINDOW(root))
		gtk_window_close(GTK_WINDOW(root));
}

static gboolean
on_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode,
		GdkModifierType mods, gpointer user_data)
{
	GtkWindow *win = user_data;
	(void)ctrl; (void)keycode; (void)mods;

	if (keyval == GDK_KEY_Escape) {
		gtk_window_close(win);
		return TRUE;
	}
	return FALSE;
}

static GtkWidget *
build_card(AppState *state, size_t idx)
{
	const PickerItem *item = &state->items[idx];
	GtkWidget *btn = gtk_button_new();
	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	GtkWidget *frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *title_lbl;

	gtk_widget_add_css_class(btn, "source-card");
	gtk_widget_add_css_class(frame, "thumb-frame");
	gtk_widget_set_size_request(frame, 280, 158);
	gtk_widget_set_overflow(frame, GTK_OVERFLOW_HIDDEN);

	if (item->rgba && item->thumb_w > 0 && item->thumb_h > 0) {
		size_t stride = (size_t)item->thumb_w * 4u;
		GBytes *bytes = g_bytes_new_static(item->rgba,
				stride * (size_t)item->thumb_h);
		GdkTexture *tex = gdk_memory_texture_new(item->thumb_w, item->thumb_h,
				GDK_MEMORY_R8G8B8A8, bytes, stride);
		GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));

		gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
		gtk_widget_set_size_request(pic, 280, 158);
		gtk_widget_set_hexpand(pic, TRUE);
		gtk_widget_set_vexpand(pic, TRUE);
		gtk_box_append(GTK_BOX(frame), pic);

		g_object_unref(tex);
		g_bytes_unref(bytes);
	} else {
		GtkWidget *icon = gtk_image_new_from_icon_name(
				item->kind == ITEM_MONITOR ? "video-display-symbolic"
				: "application-x-executable-symbolic");
		gtk_image_set_pixel_size(GTK_IMAGE(icon), 48);
		gtk_widget_set_hexpand(icon, TRUE);
		gtk_widget_set_vexpand(icon, TRUE);
		gtk_box_append(GTK_BOX(frame), icon);
	}

	gtk_box_append(GTK_BOX(vbox), frame);

	title_lbl = gtk_label_new(item->title ? item->title : item->raw);
	gtk_widget_add_css_class(title_lbl, "card-title");
	gtk_label_set_ellipsize(GTK_LABEL(title_lbl), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars(GTK_LABEL(title_lbl), 34);
	gtk_label_set_xalign(GTK_LABEL(title_lbl), 0.0f);
	gtk_box_append(GTK_BOX(vbox), title_lbl);

	if (item->subtitle && item->subtitle[0]) {
		GtkWidget *sub_lbl = gtk_label_new(item->subtitle);
		gtk_widget_add_css_class(sub_lbl, "card-subtitle");
		gtk_label_set_ellipsize(GTK_LABEL(sub_lbl), PANGO_ELLIPSIZE_END);
		gtk_label_set_max_width_chars(GTK_LABEL(sub_lbl), 38);
		gtk_label_set_xalign(GTK_LABEL(sub_lbl), 0.0f);
		gtk_box_append(GTK_BOX(vbox), sub_lbl);
	}

	gtk_button_set_child(GTK_BUTTON(btn), vbox);
	g_object_set_data(G_OBJECT(btn), "item-index", GINT_TO_POINTER((int)idx));
	g_signal_connect(btn, "clicked", G_CALLBACK(on_card_clicked), state);
	return btn;
}

static void
append_section(GtkBox *parent, AppState *state, const char *heading, ItemKind kind)
{
	GtkWidget *flow = NULL;
	size_t i, found = 0;

	for (i = 0; i < state->count; i++) {
		if (state->items[i].kind != kind)
			continue;
		if (found == 0) {
			GtkWidget *lbl = gtk_label_new(heading);
			gtk_widget_add_css_class(lbl, "section-label");
			gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
			gtk_box_append(parent, lbl);

			flow = gtk_flow_box_new();
			gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
			gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
			gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 12);
			gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 12);
			gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 3);
			gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 1);
			gtk_box_append(parent, flow);
		}
		gtk_flow_box_append(GTK_FLOW_BOX(flow), build_card(state, i));
		found++;
	}
}

static void
on_activate(GtkApplication *app, gpointer user_data)
{
	AppState *state = user_data;
	GtkWidget *win = gtk_application_window_new(app);
	GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *title = gtk_label_new("Share Screen or Window");
	GtkWidget *cancel_btn = gtk_button_new_with_label("Cancel");
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkCssProvider *css = gtk_css_provider_new();
	GtkEventController *key_ctrl = gtk_event_controller_key_new();

	gtk_css_provider_load_from_string(css, PICKER_CSS);
	gtk_style_context_add_provider_for_display(gdk_display_get_default(),
			GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(css);

	gtk_window_set_title(GTK_WINDOW(win), "Share Screen or Window");
	gtk_window_set_default_size(GTK_WINDOW(win), 960, 620);
	gtk_window_set_decorated(GTK_WINDOW(win), FALSE);

	gtk_widget_add_css_class(header, "picker-header");
	gtk_widget_add_css_class(title, "picker-title");
	gtk_widget_add_css_class(cancel_btn, "cancel-btn");
	gtk_widget_set_hexpand(title, TRUE);
	gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
	g_signal_connect(cancel_btn, "clicked", G_CALLBACK(on_cancel_clicked), NULL);

	gtk_box_append(GTK_BOX(header), title);
	gtk_box_append(GTK_BOX(header), cancel_btn);
	gtk_box_append(GTK_BOX(root), header);

	gtk_widget_set_margin_start(content, 16);
	gtk_widget_set_margin_end(content, 16);
	gtk_widget_set_margin_top(content, 8);
	gtk_widget_set_margin_bottom(content, 16);

	append_section(GTK_BOX(content), state, "SCREENS", ITEM_MONITOR);
	append_section(GTK_BOX(content), state, "WINDOWS", ITEM_WINDOW);
	append_section(GTK_BOX(content), state, "OTHER", ITEM_OTHER);

	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
			GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), content);
	gtk_box_append(GTK_BOX(root), scroll);

	g_signal_connect(key_ctrl, "key-pressed", G_CALLBACK(on_key_pressed), win);
	gtk_widget_add_controller(win, key_ctrl);

	gtk_window_set_child(GTK_WINDOW(win), root);
	gtk_window_present(GTK_WINDOW(win));
}

int
main(int argc, char *argv[])
{
	AppState state = { .selected_index = -1 };
	GtkApplication *app;
	size_t i;
	int exit_code = 1;
	(void)argc; (void)argv;

	state.items = read_stdin_items(&state.count);
	if (state.count == 0)
		return 1;

	capture_all_thumbnails(state.items, state.count);

	/* Avoid slow Vulkan/EGL shader init on NVIDIA for a short-lived picker popup */
	setenv("GSK_RENDERER", "cairo", 0);

	app = gtk_application_new("org.ohmydwl.sharepicker",
			G_APPLICATION_NON_UNIQUE);
	g_signal_connect(app, "activate", G_CALLBACK(on_activate), &state);
	g_application_run(G_APPLICATION(app), 0, NULL);
	g_object_unref(app);

	if (state.selected_index >= 0 && (size_t)state.selected_index < state.count) {
		puts(state.items[state.selected_index].raw);
		fflush(stdout);
		exit_code = 0;
	}

	for (i = 0; i < state.count; i++) {
		free(state.items[i].raw);
		free(state.items[i].key);
		free(state.items[i].title);
		free(state.items[i].subtitle);
		free(state.items[i].rgba);
	}
	free(state.items);
	return exit_code;
}
