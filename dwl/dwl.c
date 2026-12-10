/*
 * See LICENSE file for copyright and license details.
 */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <libinput.h>
#include <limits.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/libinput.h>
#include <wlr/render/allocator.h>
#include <wlr/render/swapchain.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_alpha_modifier_v1.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_ext_data_control_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_ext_foreign_toplevel_list_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_gamma_control_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_keyboard_group.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_output_power_management_v1.h>
#include <wlr/types/wlr_output_swapchain_manager.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_tearing_control_v1.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include <xkbcommon/xkbcommon.h>
#ifdef XWAYLAND
#include <wlr/xwayland.h>
#include <xcb/xcb.h>
#include <xcb/xcb_icccm.h>
#endif

#include "xdg-shell-protocol.h"
#include "dwl-ipc-unstable-v2-protocol.h"
#include "util.h"

/* macros */
#define CLEANMASK(mask)         (mask & ~WLR_MODIFIER_CAPS)
#define VISIBLEON(C, M)         ((M) && (C)->mon == (M) && ((C)->tags & (M)->tagset[(M)->seltags]))
#define TAGMASK                 ((1u << TAGCOUNT) - 1)
#define LISTEN(E, L, H)         wl_signal_add((E), ((L)->notify = (H), (L)))

/* enums */
enum { CurNormal, CurPressed, CurMove, CurResize }; /* cursor */
enum { XDGShell, LayerShell, X11 }; /* client types */
enum { LyrBg, LyrBottom, LyrTile, LyrFloat, LyrTop, LyrFS, LyrUnmanaged, LyrOverlay,
	LyrIMPopup, LyrBlock, NUM_LAYERS }; /* scene layers */

typedef union {
	int i;
	uint32_t ui;
	float f;
	const void *v;
} Arg;

typedef struct {
	unsigned int mod;
	unsigned int button;
	void (*func)(const Arg *);
	const Arg arg;
} Button;

typedef struct Monitor Monitor;
typedef struct {
	/* Must keep this field first */
	unsigned int type; /* XDGShell or X11* */

	Monitor *mon;
	struct wlr_scene_tree *scene;
	struct wlr_scene_rect *border[4]; /* top, bottom, left, right */
	struct wlr_scene_tree *scene_surface;
	struct wl_list link;
	struct wl_list flink;
	struct wlr_box geom; /* layout-relative, includes border */
	struct wlr_box prev; /* layout-relative, includes border */
	struct wlr_box current; /* geom currently shown in the scene graph */
	struct wlr_box xdg_geom; /* last committed xdg geometry for commitnotify fast path */
	struct wlr_box min_size; /* last seen min size hints */
	struct wlr_box max_size; /* last seen max size hints */
	struct wlr_box bounds; /* only width and height are used */
	struct wlr_scene_node *snapshot; /* content shown while resizing */
	union {
		struct wlr_xdg_surface *xdg;
		struct wlr_xwayland_surface *xwayland;
	} surface;
	struct wlr_xdg_toplevel_decoration_v1 *decoration;
	struct wlr_ext_foreign_toplevel_handle_v1 *foreign_toplevel_handle;
	struct wlr_scene *image_capture_scene;
	struct wlr_ext_image_capture_source_v1 *image_capture_source;
	struct wl_event_source *capture_cleanup_idle;
	struct wl_list capture_watchers; /* CaptureRef.link */
	union {
		struct wlr_scene_tree *image_capture_tree;
		struct wlr_scene_surface *image_capture_scene_surface;
	} capture;
	struct wl_listener commit;
	struct wl_listener map;
	struct wl_listener maximize;
	struct wl_listener unmap;
	struct wl_listener destroy;
	struct wl_listener set_title;
	struct wl_listener fullscreen;
	struct wl_listener set_decoration_mode;
	struct wl_listener destroy_decoration;
#ifdef XWAYLAND
	struct wl_listener activate;
	struct wl_listener associate;
	struct wl_listener dissociate;
	struct wl_listener configure;
	struct wl_listener set_geometry;
	struct wl_listener set_hints;
#endif
	uint32_t resize_serial; /* nonzero while waiting for a resized buffer */
	uint32_t capture_refs;
	uint32_t tags;
	unsigned int bw;
	float split_ratio; /* dwindle split ratio (0 defaults to 0.5) */
	float cfact; /* tile vertical weight (0 defaults to 1.0) */
	uint8_t isfloating, isurgent, isfullscreen;
} Client;

typedef struct {
	struct wl_list link;
	struct wl_resource *resource;
	Monitor *mon;
} DwlIpcOutput;

typedef struct {
	uint32_t mod;
	xkb_keysym_t keysym;
	void (*func)(const Arg *);
	const Arg arg;
} Key;

typedef struct {
	struct wlr_keyboard_group *wlr_group;
	struct wlr_keyboard *virtual_keyboard;

	xkb_keysym_t keysyms[2];
	uint32_t mods;
	struct wl_event_source *key_repeat_source;

	struct wl_listener modifiers;
	struct wl_listener key;
	struct wl_listener destroy;
} KeyboardGroup;

typedef struct {
	/* Must keep this field first */
	unsigned int type; /* LayerShell */

	Monitor *mon;
	struct wlr_scene_tree *scene;
	struct wlr_scene_tree *popups;
	struct wlr_scene_layer_surface_v1 *scene_layer;
	struct wl_list link;
	int mapped;
	struct wlr_layer_surface_v1 *layer_surface;

	struct wl_listener destroy;
	struct wl_listener unmap;
	struct wl_listener surface_commit;
} LayerSurface;

typedef struct {
	const char *symbol;
	void (*arrange)(Monitor *);
} Layout;

typedef struct {
	uint32_t state;
	uint32_t numclients;
	uint32_t is_focused_client;
} DwlIpcTagState;

typedef struct {
	struct wlr_box focused_geom;
	uint64_t title_h1, title_h2;
	uint64_t appid_h1, appid_h2;
	size_t title_len;
	size_t appid_len;
	uint32_t layout_idx;
	uint32_t active;
	uint32_t fullscreen;
	uint32_t floating;
	char ltsymbol[16];
	uint8_t valid;
	DwlIpcTagState tags[31]; /* sized for max TAGCOUNT (31); only [0..TAGCOUNT) used */
} DwlIpcState;

#define IPC_STATE_SIZE (offsetof(DwlIpcState, tags) + (TAGCOUNT) * sizeof(DwlIpcTagState))

struct Monitor {
	struct wl_list link;
	struct wl_list dwl_ipc_outputs;
	DwlIpcState ipc_cache;
	struct wlr_output *wlr_output;
	struct wlr_scene_output *scene_output;
	struct wlr_scene_rect *fullscreen_bg; /* See createmon() for info */
	struct wl_listener frame;
	struct wl_listener destroy;
	struct wl_listener request_state;
	struct wl_listener commit_lock_surface;
	struct wl_listener destroy_lock_surface;
	struct wlr_session_lock_surface_v1 *lock_surface;
	struct wlr_box m; /* monitor area, layout-relative */
	struct wlr_box w; /* window area, layout-relative */
	struct wl_list layers[4]; /* LayerSurface.link */
	const Layout *lt[2];
	unsigned int seltags;
	unsigned int sellt;
	uint32_t tagset[2];
	float mfact;
	float default_mfact;
	int nmaster;
	char ltsymbol[16];
	uint8_t asleep;
	uint8_t tearing_fails;
	uint8_t vrr_unsupported;
};

typedef struct {
	const char *name;
	float mfact;
	int nmaster;
	float scale;
	const Layout *lt;
	enum wl_output_transform rr;
	int x, y;
	int resx, resy;
	float rate;
} MonitorRule;

typedef struct {
	struct wlr_pointer_constraint_v1 *constraint;
	struct wl_listener destroy;
} PointerConstraint;

typedef struct {
	struct wl_listener commit;
	struct wl_listener destroy;
} PopupListener;

typedef struct {
	struct wl_list link; /* Client.capture_watchers */
	struct wl_listener destroy;
	Client *c;
} CaptureRef;

typedef struct {
	const char *id;
	const char *title;
	uint32_t tags;
	int isfloating;
	int monitor;
} Rule;

typedef struct {
	struct wlr_scene_tree *scene;

	struct wlr_session_lock_v1 *lock;
	struct wl_listener new_surface;
	struct wl_listener unlock;
	struct wl_listener destroy;
} SessionLock;

/* function declarations */
static void applybounds(Client *c, struct wlr_box *bbox);
static void applygeom(Client *c);
static void applymonmode(struct wlr_output *wlr_output,
		struct wlr_output_state *state, const MonitorRule *r);
static void applyrules(Client *c);
static void arrange(Monitor *m);
static void arrangelayer(Monitor *m, struct wl_list *list,
		struct wlr_box *usable_area, int exclusive);
static void arrangelayers(Monitor *m);
static void autostartexec(void);
static void axisnotify(struct wl_listener *listener, void *data);
static void buttonpress(struct wl_listener *listener, void *data);
static void capturecleanupidle(void *data);
static void capturerefdestroy(struct wl_listener *listener, void *data);
static void capturerequest(struct wl_listener *listener, void *data);
static void capturesessionnotify(struct wl_listener *listener, void *data);
static void destroycapture(Client *c);
static void chvt(const Arg *arg);
static void checkidleinhibitor(struct wlr_surface *exclude);
static void cleanup(void);
static void cleanupmon(struct wl_listener *listener, void *data);
static void cleanuplisteners(void);
static int client_occluded_by_fullscreen(Client *c);
static void closemon(Monitor *m);
static void updatefullscreenlayers(Monitor *m);
static void commitlayersurfacenotify(struct wl_listener *listener, void *data);
static void commitlocksurface(struct wl_listener *listener, void *data);
static void commitnotify(struct wl_listener *listener, void *data);
static void commitpopup(struct wl_listener *listener, void *data);
static void createdecoration(struct wl_listener *listener, void *data);
static void createidleinhibitor(struct wl_listener *listener, void *data);
static void createkeyboard(struct wlr_keyboard *keyboard);
static KeyboardGroup *createkeyboardgroup(struct xkb_keymap *shared_keymap);
static void createlayersurface(struct wl_listener *listener, void *data);
static void createlocksurface(struct wl_listener *listener, void *data);
static void createmon(struct wl_listener *listener, void *data);
static void createnotify(struct wl_listener *listener, void *data);
static void createpointer(struct wlr_pointer *pointer);
static void createpointerconstraint(struct wl_listener *listener, void *data);
static void createpopup(struct wl_listener *listener, void *data);
static void cursorconstrain(struct wlr_pointer_constraint_v1 *constraint);
static void cursorframe(struct wl_listener *listener, void *data);
static void cursorwarptohint(void);
static void destroydecoration(struct wl_listener *listener, void *data);
static void destroydragicon(struct wl_listener *listener, void *data);
static void destroyidleinhibitor(struct wl_listener *listener, void *data);
static void destroylayersurfacenotify(struct wl_listener *listener, void *data);
static void destroylock(SessionLock *lock, int unlocked);
static void destroylocksurface(struct wl_listener *listener, void *data);
static void destroynotify(struct wl_listener *listener, void *data);
static void destroypointerconstraint(struct wl_listener *listener, void *data);
static void destroypopup(struct wl_listener *listener, void *data);
static void destroysessionlock(struct wl_listener *listener, void *data);
static void destroykeyboardgroup(struct wl_listener *listener, void *data);
static void dwl_ipc_manager_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id);
static void dwl_ipc_manager_destroy(struct wl_resource *resource);
static void dwl_ipc_manager_get_output(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *output);
static void dwl_ipc_manager_release(struct wl_client *client, struct wl_resource *resource);
static void dwl_ipc_output_destroy(struct wl_resource *resource);
static void dwl_ipc_output_printstatus(Monitor *monitor);
static void dwl_ipc_output_printstatus_to(DwlIpcOutput *ipc_output);
static void dwl_ipc_output_set_client_tags(struct wl_client *client, struct wl_resource *resource, uint32_t and_tags, uint32_t xor_tags);
static void dwl_ipc_output_set_layout(struct wl_client *client, struct wl_resource *resource, uint32_t index);
static void dwl_ipc_output_set_tags(struct wl_client *client, struct wl_resource *resource, uint32_t tagmask, uint32_t toggle_tagset);
static void dwl_ipc_output_release(struct wl_client *client, struct wl_resource *resource);
static const MonitorRule *findmonrule(struct wlr_output *wlr_output);
static void focusclient(Client *c, LayerSurface *l, int lift);
static void focusdir(const Arg *arg);
static void swapdir(const Arg *arg);
static Client *focustop(Monitor *m);
static void fullscreennotify(struct wl_listener *listener, void *data);
static void gpureset(struct wl_listener *listener, void *data);
static void handlesig(int signo);
static void inputdevice(struct wl_listener *listener, void *data);
static const Key *keybinding(uint32_t mods, xkb_keysym_t sym);
static void keypress(struct wl_listener *listener, void *data);
static void keypressmod(struct wl_listener *listener, void *data);
static int keyrepeat(void *data);
static void killclient(const Arg *arg);
static void locksession(struct wl_listener *listener, void *data);
static void mapnotify(struct wl_listener *listener, void *data);
static void maximizenotify(struct wl_listener *listener, void *data);
static void motionabsolute(struct wl_listener *listener, void *data);
static char **monoff(struct wlr_output *wlr_output);
static void motionnotify(uint32_t time, struct wlr_input_device *device, double sx,
		double sy, double sx_unaccel, double sy_unaccel);
static void motionrelative(struct wl_listener *listener, void *data);
static void moveresize(const Arg *arg);
static void outputmgrapply(struct wl_listener *listener, void *data);
static void outputmgrapplyortest(struct wlr_output_configuration_v1 *config, int test);
static void outputmgrtest(struct wl_listener *listener, void *data);
static void pointerfocus(Client *c, LayerSurface* l, struct wlr_surface *surface,
		double sx, double sy, uint32_t time);
static void printstatus(void);
static void powermgrsetmode(struct wl_listener *listener, void *data);
static void quit(const Arg *arg);
static void rendermon(struct wl_listener *listener, void *data);
static void requestdecorationmode(struct wl_listener *listener, void *data);
static void requeststartdrag(struct wl_listener *listener, void *data);
static void requestmonstate(struct wl_listener *listener, void *data);
static void resize(Client *c, struct wlr_box geo, int interact);
static void resizewin(const Arg *arg);
static void run(char *startup_cmd);
static void setcursor(struct wl_listener *listener, void *data);
static void setcursorshape(struct wl_listener *listener, void *data);
static void setfloating(Client *c, int floating);
static void setfullscreen(Client *c, int fullscreen);
static void setlayout(const Arg *arg);
static void setmon(Client *c, Monitor *m, uint32_t newtags);
static void setmonoff(struct wlr_output *wlr_output, int off);
static void setpsel(struct wl_listener *listener, void *data);
static void setsel(struct wl_listener *listener, void *data);
static void setup(void);
static struct wlr_scene_node *snapshot(struct wlr_scene_node *node,
		struct wlr_scene_tree *parent, void *data);
static void spawn(const Arg *arg);
static void startdrag(struct wl_listener *listener, void *data);
static void tag(const Arg *arg);
static void tile(Monitor *m);
static void dwindle(Monitor *m);
static void togglefloating(const Arg *arg);
static void togglefullscreen(const Arg *arg);
static void toggletag(const Arg *arg);
static void toggleview(const Arg *arg);
static void transactionapply(void);
static void transactioncheck(void *data);
static void transactioncommit(Client *c, int ready);
static void transactionschedule(void);
static int transactiontimeout(void *data);
static void unlocksession(struct wl_listener *listener, void *data);
static void unmaplayersurfacenotify(struct wl_listener *listener, void *data);
static void unmapnotify(struct wl_listener *listener, void *data);
static void updatemons(struct wl_listener *listener, void *data);
static void updatetitle(struct wl_listener *listener, void *data);
static void urgent(struct wl_listener *listener, void *data);
static void view(const Arg *arg);
static void virtualkeyboard(struct wl_listener *listener, void *data);
static Monitor *xytomon(double x, double y);
static void xytonode(double x, double y, struct wlr_surface **psurface,
		Client **pc, LayerSurface **pl, double *nx, double *ny);

/* variables */
static pid_t child_pid = -1;
static int locked;
static Client *focused_client;
static struct wl_display *dpy;
static struct wl_event_loop *event_loop;
static struct wlr_backend *backend;
static struct wlr_scene *scene;
static struct wlr_scene_tree *layers[NUM_LAYERS];
static struct wlr_scene_tree *drag_icon;
/* Map from ZWLR_LAYER_SHELL_* constants to Lyr* enum */
static const int layermap[] = { LyrBg, LyrBottom, LyrTop, LyrOverlay };
static struct wlr_renderer *drw;
static struct wlr_allocator *alloc;
static struct wlr_compositor *compositor;
static struct wlr_session *session;

static struct wlr_xdg_shell *xdg_shell;
static struct wlr_xdg_activation_v1 *activation;
static struct wlr_xdg_decoration_manager_v1 *xdg_decoration_mgr;
static struct wl_list clients; /* tiling order */
static struct wl_list fstack;  /* focus order */
static struct wlr_idle_notifier_v1 *idle_notifier;
static struct wlr_idle_inhibit_manager_v1 *idle_inhibit_mgr;
static struct wlr_layer_shell_v1 *layer_shell;
static struct wlr_output_manager_v1 *output_mgr;
static struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_mgr;
static struct wlr_cursor_shape_manager_v1 *cursor_shape_mgr;
static struct wlr_output_power_manager_v1 *power_mgr;
static struct wlr_tearing_control_manager_v1 *tearing_control_mgr;
static struct wlr_ext_foreign_toplevel_list_v1 *foreign_toplevel_list;
static struct wlr_ext_image_copy_capture_manager_v1 *image_copy_capture_mgr;
static struct wlr_ext_foreign_toplevel_image_capture_source_manager_v1 *ext_foreign_toplevel_image_capture_source_manager_v1;

static struct wlr_pointer_constraints_v1 *pointer_constraints;
static struct wlr_relative_pointer_manager_v1 *relative_pointer_mgr;
static struct wlr_pointer_constraint_v1 *active_constraint;

static struct wlr_cursor *cursor;
static struct wlr_xcursor_manager *cursor_mgr;

static struct wlr_scene_rect *root_bg;
static struct wlr_session_lock_manager_v1 *session_lock_mgr;
static struct wlr_scene_rect *locked_bg;
static struct wlr_session_lock_v1 *cur_lock;

static struct wlr_seat *seat;
static KeyboardGroup *kb_group;
static unsigned int cursor_mode;
static Client *grabc;
static int grabcx, grabcy; /* client-relative */

static struct wlr_output_layout *output_layout;
static struct wlr_box sgeom;
static struct wl_list mons;
static Monitor *selmon;
static struct wl_event_source *status_idle; /* pending coalesced printstatus() */
static size_t ipc_output_count;
static int cursor_is_default;
static uint64_t consumed[(KEY_MAX + 64) / 64];
#define CONSUMED_GET(k)   ((k) <= KEY_MAX && (consumed[(k) >> 6] & (1ULL << ((k) & 63))))
#define CONSUMED_SET(k)   do { if ((k) <= KEY_MAX) consumed[(k) >> 6] |= (1ULL << ((k) & 63)); } while (0)
#define CONSUMED_CLEAR(k) do { if ((k) <= KEY_MAX) consumed[(k) >> 6] &= ~(1ULL << ((k) & 63)); } while (0)

/* Transactions: the scene graph is updated only once all visible clients have
 * committed buffers with their new size, or after TRANSACTION_TIMEOUT ms */
#define TRANSACTION_TIMEOUT 100
static struct wl_event_source *transaction_idle;
static struct wl_event_source *transaction_timer;
static int transaction_waiting;
static struct wl_array ghosts; /* struct wlr_scene_node *, unmapped clients */
static struct wl_array offmons; /* char *, names of outputs turned off by clients */

/* global event handlers */
static struct wl_listener cursor_axis = {.notify = axisnotify};
static struct wl_listener cursor_button = {.notify = buttonpress};
static struct wl_listener cursor_frame = {.notify = cursorframe};
static struct wl_listener cursor_motion = {.notify = motionrelative};
static struct wl_listener cursor_motion_absolute = {.notify = motionabsolute};
static struct wl_listener gpu_reset = {.notify = gpureset};
static struct wl_listener layout_change = {.notify = updatemons};
static struct wl_listener new_idle_inhibitor = {.notify = createidleinhibitor};
static struct wl_listener new_input_device = {.notify = inputdevice};
static struct wl_listener new_virtual_keyboard = {.notify = virtualkeyboard};
static struct wl_listener new_pointer_constraint = {.notify = createpointerconstraint};
static struct wl_listener new_output = {.notify = createmon};
static struct wl_listener new_xdg_toplevel = {.notify = createnotify};
static struct wl_listener new_xdg_popup = {.notify = createpopup};
static struct wl_listener new_xdg_decoration = {.notify = createdecoration};
static struct wl_listener new_layer_surface = {.notify = createlayersurface};
static struct wl_listener output_mgr_apply = {.notify = outputmgrapply};
static struct wl_listener output_mgr_test = {.notify = outputmgrtest};
static struct wl_listener output_power_mgr_set_mode = {.notify = powermgrsetmode};
static struct wl_listener request_activate = {.notify = urgent};
static struct wl_listener request_cursor = {.notify = setcursor};
static struct wl_listener request_set_psel = {.notify = setpsel};
static struct wl_listener request_set_sel = {.notify = setsel};
static struct wl_listener request_set_cursor_shape = {.notify = setcursorshape};
static struct wl_listener request_start_drag = {.notify = requeststartdrag};
static struct wl_listener start_drag = {.notify = startdrag};
static struct wl_listener drag_icon_destroy = {.notify = destroydragicon};
static struct wl_listener new_session_lock = {.notify = locksession};
static struct wl_listener new_foreign_toplevel_capture_request = {.notify = capturerequest};
static struct wl_listener new_image_copy_capture_session = {.notify = capturesessionnotify};

static struct zdwl_ipc_manager_v2_interface dwl_manager_implementation = {.release = dwl_ipc_manager_release, .get_output = dwl_ipc_manager_get_output};
static struct zdwl_ipc_output_v2_interface dwl_output_implementation = {.release = dwl_ipc_output_release, .set_tags = dwl_ipc_output_set_tags, .set_layout = dwl_ipc_output_set_layout, .set_client_tags = dwl_ipc_output_set_client_tags};

#ifdef XWAYLAND
static void activatex11(struct wl_listener *listener, void *data);
static void associatex11(struct wl_listener *listener, void *data);
static void commitx11(struct wl_listener *listener, void *data);
static void configurex11(struct wl_listener *listener, void *data);
static void createnotifyx11(struct wl_listener *listener, void *data);
static void dissociatex11(struct wl_listener *listener, void *data);
static void setgeometryx11(struct wl_listener *listener, void *data);
static void sethints(struct wl_listener *listener, void *data);
static void xwaylandready(struct wl_listener *listener, void *data);
static struct wl_listener new_xwayland_surface = {.notify = createnotifyx11};
static struct wl_listener xwayland_ready = {.notify = xwaylandready};
static struct wlr_xwayland *xwayland;
#endif

static pid_t *autostart_pids;
static size_t autostart_len;

/* configuration, allows nested code to access above variables */
#include "config.h"

/* attempt to encapsulate suck into one file */
#include "client.h"

#include "ime.h"

/* function implementations */
void
applybounds(Client *c, struct wlr_box *bbox)
{
	/* set minimum client size to 1 */
	c->geom.width = MAX(1 + 2 * (int)c->bw, c->geom.width);
	c->geom.height = MAX(1 + 2 * (int)c->bw, c->geom.height);

	if (c->isfloating && !c->isfullscreen) {
		struct wlr_box min = {0}, max = {0};
		client_get_size_hints(c, &max, &min);
		c->geom.width = MAX(min.width + 2 * (int)c->bw, c->geom.width);
		c->geom.height = MAX(min.height + 2 * (int)c->bw, c->geom.height);
		/* Some clients set their max size to INT_MAX, which does not violate the
		 * protocol but it's unnecesary, as they can set their max size to zero. */
		if (max.width > 0 && 2 * (int)c->bw <= INT_MAX - max.width) /* Checks for overflow */
			c->geom.width = MIN(max.width + 2 * (int)c->bw, c->geom.width);
		if (max.height > 0 && 2 * (int)c->bw <= INT_MAX - max.height) /* Checks for overflow */
			c->geom.height = MIN(max.height + 2 * (int)c->bw, c->geom.height);
	}

	if (c->geom.x >= bbox->x + bbox->width)
		c->geom.x = bbox->x + bbox->width - c->geom.width;
	if (c->geom.y >= bbox->y + bbox->height)
		c->geom.y = bbox->y + bbox->height - c->geom.height;
	if (c->geom.x + c->geom.width <= bbox->x)
		c->geom.x = bbox->x;
	if (c->geom.y + c->geom.height <= bbox->y)
		c->geom.y = bbox->y;
}

void
applygeom(Client *c)
{
	struct wlr_box clip;
	Client *p = client_get_parent(c);

	/* We move all floating clients to LyrTile while in floating layout
	 * to avoid "real" floating clients be always on top */
	wlr_scene_node_reparent(&c->scene->node, layers[c->isfullscreen
			|| (p && p->isfullscreen) ? LyrFS
			: c->isfloating && c->mon->lt[c->mon->sellt]->arrange ? LyrFloat
			: LyrTile]);

	c->current = c->geom;
	if (c->snapshot) {
		wlr_scene_node_destroy(c->snapshot);
		c->snapshot = NULL;
		wlr_scene_node_set_enabled(&c->scene_surface->node, 1);
	}

	/* Update scene-graph, including borders */
	wlr_scene_node_set_position(&c->scene->node, c->geom.x, c->geom.y);
	wlr_scene_node_set_position(&c->scene_surface->node, c->bw, c->bw);
	wlr_scene_rect_set_size(c->border[0], c->geom.width, c->bw);
	wlr_scene_rect_set_size(c->border[1], c->geom.width, c->bw);
	wlr_scene_rect_set_size(c->border[2], c->bw, c->geom.height - 2 * c->bw);
	wlr_scene_rect_set_size(c->border[3], c->bw, c->geom.height - 2 * c->bw);
	wlr_scene_node_set_position(&c->border[1]->node, 0, c->geom.height - c->bw);
	wlr_scene_node_set_position(&c->border[2]->node, 0, c->bw);
	wlr_scene_node_set_position(&c->border[3]->node, c->geom.width - c->bw, c->bw);

	client_get_clip(c, &clip);
	wlr_scene_subsurface_tree_set_clip(&c->scene_surface->node, &clip);
}

void
applymonmode(struct wlr_output *wlr_output, struct wlr_output_state *state,
		const MonitorRule *r)
{
	struct wlr_output_mode *preferred = wlr_output_preferred_mode(wlr_output);
	struct wlr_output_mode *mode, *best = NULL;
	int32_t tw, th, target_mhz = 0;
	long long best_diff = LLONG_MAX;

	if (!r || (r->resx <= 0 && r->resy <= 0 && r->rate <= 0.0f)) {
		if (preferred)
			wlr_output_state_set_mode(state, preferred);
		return;
	}

	if (r->resx > 0 && r->resy > 0) {
		tw = r->resx;
		th = r->resy;
	} else if (preferred) {
		tw = preferred->width;
		th = preferred->height;
	} else {
		return;
	}

	if (r->rate > 0.0f)
		target_mhz = (int32_t)llround((double)r->rate * 1000.0);

	wl_list_for_each(mode, &wlr_output->modes, link) {
		if (mode->width != tw || mode->height != th)
			continue;
		if (target_mhz > 0) {
			long long diff = llabs((long long)mode->refresh - (long long)target_mhz);
			if (!best || diff < best_diff) {
				best = mode;
				best_diff = diff;
			}
		} else if (!best || mode->refresh > best->refresh
				|| (mode->refresh == best->refresh && mode->preferred)) {
			best = mode;
		}
	}

	/* Prefer a matching fixed EDID mode (within +/-1.0 Hz when rate is given) */
	if (best && (target_mhz == 0 || best_diff <= 1000)) {
		wlr_output_state_set_mode(state, best);
		if (wlr_output_test_state(wlr_output, state))
			return;
	}

	/* Try a custom mode (also handles Wayland/X11/headless backends with no fixed modes) */
	wlr_output_state_set_custom_mode(state, tw, th, target_mhz);
	if (wlr_output_test_state(wlr_output, state))
		return;

	/* Fall back to closest fixed mode at the requested resolution */
	if (best) {
		wlr_output_state_set_mode(state, best);
		if (wlr_output_test_state(wlr_output, state)) {
			wlr_log(WLR_INFO, "%s: requested %.2f Hz unavailable, using %dx%d@%.2fHz",
					wlr_output->name, (double)r->rate,
					best->width, best->height, (double)best->refresh / 1000.0);
			return;
		}
	}

	/* Final fallback: preferred mode so the monitor never ends up blank */
	wlr_log(WLR_ERROR, "%s: failed to apply configured mode %dx%d@%.2fHz, falling back to preferred",
			wlr_output->name, tw, th, (double)r->rate);
	if (preferred)
		wlr_output_state_set_mode(state, preferred);
	else
		state->committed &= ~WLR_OUTPUT_STATE_MODE;
}

void
applyrules(Client *c)
{
	/* rule matching */
	const char *appid, *title;
	uint32_t newtags = 0;
	int i;
	const Rule *r;
	Monitor *mon = selmon, *m;

	appid = client_get_appid(c);
	title = client_get_title(c);

	for (r = rules; r < END(rules); r++) {
		if ((!r->title || strstr(title, r->title))
				&& (!r->id || strstr(appid, r->id))) {
			c->isfloating = r->isfloating;
			newtags |= r->tags;
			i = 0;
			wl_list_for_each(m, &mons, link) {
				if (r->monitor == i++)
					mon = m;
			}
		}
	}

	c->isfloating |= client_is_float_type(c);
	setmon(c, mon, newtags);
}

void
arrange(Monitor *m)
{
	Client *c;

	if (!m->wlr_output->enabled)
		return;

	m->tearing_fails = 0;

	wl_list_for_each(c, &clients, link) {
		if (c->mon == m) {
			int visible = VISIBLEON(c, m) && !client_occluded_by_fullscreen(c);
			client_set_suspended(c, !visible && !c->capture_refs);
		}
	}

	snprintf(m->ltsymbol, sizeof(m->ltsymbol), "%s", m->lt[m->sellt]->symbol);

	if (m->lt[m->sellt]->arrange)
		m->lt[m->sellt]->arrange(m);

	transactionschedule();
}

void
arrangelayer(Monitor *m, struct wl_list *list, struct wlr_box *usable_area, int exclusive)
{
	LayerSurface *l;
	struct wlr_box full_area = m->m;

	wl_list_for_each(l, list, link) {
		struct wlr_layer_surface_v1 *layer_surface = l->layer_surface;

		if (!layer_surface->initialized)
			continue;

		if (exclusive != (layer_surface->current.exclusive_zone > 0))
			continue;

		wlr_scene_layer_surface_v1_configure(l->scene_layer, &full_area, usable_area);
		wlr_scene_node_set_position(&l->popups->node, l->scene->node.x, l->scene->node.y);
	}
}

void
arrangelayers(Monitor *m)
{
	int i;
	struct wlr_box usable_area = m->m;
	LayerSurface *l;
	uint32_t layers_above_shell[] = {
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
		ZWLR_LAYER_SHELL_V1_LAYER_TOP,
	};
	if (!m->wlr_output->enabled)
		return;

	m->tearing_fails = 0;

	/* Arrange exclusive surfaces from top->bottom */
	for (i = 3; i >= 0; i--)
		arrangelayer(m, &m->layers[i], &usable_area, 1);

	if (!wlr_box_equal(&usable_area, &m->w)) {
		m->w = usable_area;
		arrange(m);
	}

	/* Arrange non-exclusive surfaces from top->bottom */
	for (i = 3; i >= 0; i--)
		arrangelayer(m, &m->layers[i], &usable_area, 0);

	updatefullscreenlayers(m);

	/* Find topmost keyboard interactive layer that has indicated it wants
	 * exclusive access to the keyboard, if such a layer exists */
	for (i = 0; i < (int)LENGTH(layers_above_shell); i++) {
		wl_list_for_each_reverse(l, &m->layers[layers_above_shell[i]], link) {
			if (locked ||
					l->layer_surface->current.keyboard_interactive != ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE ||
					!l->mapped)
				continue;
			focusclient(NULL, l, 0);
			return;
		}
	}
}

void
autostartexec(void)
{
	const char *const *p;
	sigset_t chld, old;
	size_t i = 0;

	/* count entries */
	autostart_len = 0;
	for (p = autostart; *p; autostart_len++, p++)
		while (*++p);

	if (autostart_len == 0)
		return;

	autostart_pids = ecalloc(autostart_len, sizeof(*autostart_pids));
	sigemptyset(&chld);
	sigaddset(&chld, SIGCHLD);
	sigprocmask(SIG_BLOCK, &chld, &old);

	for (p = autostart; *p; i++, p++) {
		pid_t pid = fork();
		if (pid == 0) {
			int fd;
			sigprocmask(SIG_SETMASK, &old, NULL);
			if ((fd = open("/dev/null", O_RDWR)) >= 0) {
				dup2(fd, STDIN_FILENO);
				if (fd > STDERR_FILENO)
					close(fd);
			}
			dup2(STDERR_FILENO, STDOUT_FILENO);
			setsid();
			execvp(*p, (char *const *)p);
			fprintf(stderr, "dwl: execvp %s: %s\n", *p, strerror(errno));
			_exit(127);
		}
		if (pid < 0) {
			perror("dwl: autostart fork");
			autostart_pids[i] = -1;
		} else {
			autostart_pids[i] = pid;
		}
		/* skip arguments */
		while (*++p);
	}

	sigprocmask(SIG_SETMASK, &old, NULL);
}

void
axisnotify(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits an axis event,
	 * for example when you move the scroll wheel. */
	struct wlr_pointer_axis_event *event = data;

	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);

	/* Notify the client with pointer focus of the axis event. */
	wlr_seat_pointer_notify_axis(seat,
			event->time_msec, event->orientation, event->delta,
			event->delta_discrete, event->source, event->relative_direction);
}

void
buttonpress(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_button_event *event = data;
	struct wlr_keyboard *keyboard;
	uint32_t mods;
	Client *c = NULL;
	LayerSurface *l = NULL;
	const Button *b;

	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);

	switch (event->state) {
	case WL_POINTER_BUTTON_STATE_PRESSED:
		cursor_mode = CurPressed;
		selmon = xytomon(cursor->x, cursor->y);
		if (locked)
			break;

		/* Change focus if the button was _pressed_ over a client
		   or a layer surface with on-demand keyboard interactivity */
		xytonode(cursor->x, cursor->y, NULL, &c, &l, NULL, NULL);
		if (c && (!client_is_unmanaged(c) || client_wants_focus(c))) {
			focusclient(c, NULL, 1);
		} else if (l && l->layer_surface->current.keyboard_interactive) {
			focusclient(NULL, l, 0);
		}

		keyboard = wlr_seat_get_keyboard(seat);
		mods = keyboard ? wlr_keyboard_get_modifiers(keyboard) : 0;
		for (b = buttons; b < END(buttons); b++) {
			if (CLEANMASK(mods) == CLEANMASK(b->mod) &&
					event->button == b->button && b->func) {
				b->func(&b->arg);
				return;
			}
		}
		break;
	case WL_POINTER_BUTTON_STATE_RELEASED:
		/* If you released any buttons, we exit interactive move/resize mode. */
		if (!locked && cursor_mode != CurNormal && cursor_mode != CurPressed) {
			cursor_mode = CurNormal;
			/* Update the cursor */
			wlr_seat_pointer_clear_focus(seat);
			motionnotify(0, NULL, 0, 0, 0, 0);
			/* Drop the window off on its new monitor */
			selmon = xytomon(cursor->x, cursor->y);
			if (grabc)
				setmon(grabc, selmon, 0);
			grabc = NULL;
			return;
		}
		cursor_mode = CurNormal;
		break;
	}
	/* If the event wasn't handled by the compositor, notify the client with
	 * pointer focus that a button press has occurred */
	wlr_seat_pointer_notify_button(seat,
			event->time_msec, event->button, event->state);
}

void
destroycapture(Client *c)
{
	CaptureRef *ref, *tmp;

	if (c->capture_cleanup_idle) {
		wl_event_source_remove(c->capture_cleanup_idle);
		c->capture_cleanup_idle = NULL;
	}
	wl_list_for_each_safe(ref, tmp, &c->capture_watchers, link) {
		wl_list_remove(&ref->destroy.link);
		wl_list_remove(&ref->link);
		free(ref);
	}
	c->capture_refs = 0;

	if (c->image_capture_scene) {
#ifdef XWAYLAND
		if (c->type != XDGShell && c->capture.image_capture_scene_surface) {
			wlr_scene_node_destroy(&c->capture.image_capture_scene_surface->buffer->node);
			c->capture.image_capture_scene_surface = NULL;
		}
#endif
		wlr_scene_node_destroy(&c->image_capture_scene->tree.node);
		c->image_capture_scene = NULL;
	}
	c->capture.image_capture_tree = NULL;
	c->image_capture_source = NULL;
}

void
capturecleanupidle(void *data)
{
	Client *c = data;

	c->capture_cleanup_idle = NULL;
	if (c->capture_refs > 0)
		return;

	destroycapture(c);
	if (c->mon && client_surface(c) && client_surface(c)->mapped)
		client_set_suspended(c, !(VISIBLEON(c, c->mon)
				&& !client_occluded_by_fullscreen(c)));
}

void
capturerefdestroy(struct wl_listener *listener, void *data)
{
	CaptureRef *ref = wl_container_of(listener, ref, destroy);
	Client *c = ref->c;

	wl_list_remove(&ref->destroy.link);
	wl_list_remove(&ref->link);
	free(ref);

	if (c && c->capture_refs > 0 && --c->capture_refs == 0 && !c->capture_cleanup_idle)
		c->capture_cleanup_idle = wl_event_loop_add_idle(event_loop, capturecleanupidle, c);
}

void
capturesessionnotify(struct wl_listener *listener, void *data)
{
	struct wlr_ext_image_copy_capture_session_v1 *cap_session = data;
	Client *c;
	CaptureRef *ref;

	wl_list_for_each(c, &clients, link) {
		if (c->image_capture_source && c->image_capture_source == cap_session->source) {
			if (c->capture_cleanup_idle) {
				wl_event_source_remove(c->capture_cleanup_idle);
				c->capture_cleanup_idle = NULL;
			}
			ref = ecalloc(1, sizeof(*ref));
			ref->c = c;
			wl_list_insert(&c->capture_watchers, &ref->link);
			c->capture_refs++;
			LISTEN(&cap_session->events.destroy, &ref->destroy, capturerefdestroy);
			return;
		}
	}
}

void
capturerequest(struct wl_listener *listener, void *data)
{
	struct wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request *request = data;
	Client *view = request->toplevel_handle->data;
	CaptureRef *ref;

	if (!view)
		return;

	if (view->capture_cleanup_idle) {
		wl_event_source_remove(view->capture_cleanup_idle);
		view->capture_cleanup_idle = NULL;
	}

	if (!view->image_capture_scene) {
		if (!client_surface(view) || !client_surface(view)->mapped)
			return;
		view->image_capture_scene = wlr_scene_create();
		if (view->type == XDGShell)
			view->capture.image_capture_tree = wlr_scene_xdg_surface_create(
					&view->image_capture_scene->tree, view->surface.xdg);
#ifdef XWAYLAND
		else
			view->capture.image_capture_scene_surface = wlr_scene_surface_create(
					&view->image_capture_scene->tree, view->surface.xwayland->surface);
#endif
	}

	if (!view->image_capture_source) {
		view->image_capture_source = wlr_ext_image_capture_source_v1_create_with_scene_node(
				&view->image_capture_scene->tree.node, event_loop, alloc, drw);
		if (!view->image_capture_source) {
			if (view->capture_refs == 0)
				destroycapture(view);
			return;
		}
	}

	if (!wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request_accept(
			request, view->image_capture_source)) {
		if (view->capture_refs == 0)
			destroycapture(view);
		return;
	}

	if (!wl_list_empty(&view->image_capture_source->resources)) {
		struct wl_resource *res = wl_resource_from_link(
				view->image_capture_source->resources.next);
		ref = ecalloc(1, sizeof(*ref));
		ref->c = view;
		wl_list_insert(&view->capture_watchers, &ref->link);
		view->capture_refs++;
		ref->destroy.notify = capturerefdestroy;
		wl_resource_add_destroy_listener(res, &ref->destroy);
	}

	client_set_suspended(view, 0);
}

void
chvt(const Arg *arg)
{
	wlr_session_change_vt(session, arg->ui);
}

void
checkidleinhibitor(struct wlr_surface *exclude)
{
	int inhibited = 0, unused_lx, unused_ly;
	struct wlr_idle_inhibitor_v1 *inhibitor;
	wl_list_for_each(inhibitor, &idle_inhibit_mgr->inhibitors, link) {
		struct wlr_surface *surface = wlr_surface_get_root_surface(inhibitor->surface);
		struct wlr_scene_tree *tree = surface->data;
		if (exclude != surface && (bypass_surface_visibility || (!tree
				|| wlr_scene_node_coords(&tree->node, &unused_lx, &unused_ly)))) {
			inhibited = 1;
			break;
		}
	}

	wlr_idle_notifier_v1_set_inhibited(idle_notifier, inhibited);
}

static void
reapchildren(void)
{
	sigset_t chld, old;
	size_t i, alive;
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 10000000L }; /* 10 ms */
	int attempt;

	sigemptyset(&chld);
	sigaddset(&chld, SIGCHLD);
	sigprocmask(SIG_BLOCK, &chld, &old);

	if (autostart_pids) {
		for (i = 0; i < autostart_len; i++) {
			if (autostart_pids[i] > 0)
				kill(-autostart_pids[i], SIGTERM);
		}
	}
	if (child_pid > 0)
		kill(-child_pid, SIGTERM);

	for (attempt = 0; attempt < 100; attempt++) {
		alive = 0;
		if (autostart_pids) {
			for (i = 0; i < autostart_len; i++) {
				if (autostart_pids[i] <= 0)
					continue;
				if (waitpid(autostart_pids[i], NULL, WNOHANG) == 0)
					alive++;
				else
					autostart_pids[i] = -1;
			}
		}
		if (child_pid > 0) {
			if (waitpid(child_pid, NULL, WNOHANG) == 0)
				alive++;
			else
				child_pid = -1;
		}
		if (!alive)
			break;
		nanosleep(&ts, NULL);
	}

	if (autostart_pids) {
		for (i = 0; i < autostart_len; i++) {
			if (autostart_pids[i] > 0) {
				kill(-autostart_pids[i], SIGKILL);
				waitpid(autostart_pids[i], NULL, 0);
				autostart_pids[i] = -1;
			}
		}
		free(autostart_pids);
		autostart_pids = NULL;
		autostart_len = 0;
	}
	if (child_pid > 0) {
		kill(-child_pid, SIGKILL);
		waitpid(child_pid, NULL, 0);
		child_pid = -1;
	}

	sigprocmask(SIG_SETMASK, &old, NULL);
}

void
cleanup(void)
{
	char **name;

	cleanuplisteners();
#ifdef XWAYLAND
	if (xwayland) {
		wlr_xwayland_destroy(xwayland);
		xwayland = NULL;
	}
#endif
	if (status_idle) {
		wl_event_source_remove(status_idle);
		status_idle = NULL;
	}
	wl_display_destroy_clients(dpy);

	/* Terminate child processes with a bounded grace period so logout never hangs */
	reapchildren();
	wlr_xcursor_manager_destroy(cursor_mgr);

	destroykeyboardgroup(&kb_group->destroy, NULL);

	input_method_relay_finish(input_method_relay);
	input_method_relay = NULL;

	/* If it's not destroyed manually, it will cause a use-after-free of wlr_seat.
	 * Destroy it until it's fixed on the wlroots side */
	wlr_backend_destroy(backend);

	if (transaction_idle)
		wl_event_source_remove(transaction_idle);
	wl_event_source_remove(transaction_timer);
	wl_array_release(&ghosts);
	wl_array_for_each(name, &offmons)
		free(*name);
	wl_array_release(&offmons);

	wl_display_destroy(dpy);
	/* Destroy after the wayland display (when the monitors are already destroyed)
	   to avoid destroying them with an invalid scene output. */
	wlr_scene_node_destroy(&scene->tree.node);

}

void
cleanupmon(struct wl_listener *listener, void *data)
{
	Monitor *m = wl_container_of(listener, m, destroy);
	LayerSurface *l, *tmp;
	size_t i;

	DwlIpcOutput *ipc_output, *ipc_output_tmp;
	wl_list_for_each_safe(ipc_output, ipc_output_tmp, &m->dwl_ipc_outputs, link)
		wl_resource_destroy(ipc_output->resource);

	/* m->layers[i] are intentionally not unlinked */
	for (i = 0; i < LENGTH(m->layers); i++) {
		wl_list_for_each_safe(l, tmp, &m->layers[i], link)
			wlr_layer_surface_v1_destroy(l->layer_surface);
	}

	wl_list_remove(&m->destroy.link);
	wl_list_remove(&m->frame.link);
	wl_list_remove(&m->link);
	wl_list_remove(&m->request_state.link);
	if (m->lock_surface)
		destroylocksurface(&m->destroy_lock_surface, NULL);
	m->wlr_output->data = NULL;
	wlr_output_layout_remove(output_layout, m->wlr_output);
	wlr_scene_output_destroy(m->scene_output);

	closemon(m);
	wlr_scene_node_destroy(&m->fullscreen_bg->node);
	free(m);
}

void
cleanuplisteners(void)
{
	wl_list_remove(&cursor_axis.link);
	wl_list_remove(&cursor_button.link);
	wl_list_remove(&cursor_frame.link);
	wl_list_remove(&cursor_motion.link);
	wl_list_remove(&cursor_motion_absolute.link);
	wl_list_remove(&gpu_reset.link);
	wl_list_remove(&new_idle_inhibitor.link);
	wl_list_remove(&layout_change.link);
	wl_list_remove(&new_input_device.link);
	wl_list_remove(&new_virtual_keyboard.link);
	wl_list_remove(&new_pointer_constraint.link);
	wl_list_remove(&new_output.link);
	wl_list_remove(&new_xdg_toplevel.link);
	wl_list_remove(&new_xdg_decoration.link);
	wl_list_remove(&new_xdg_popup.link);
	wl_list_remove(&new_layer_surface.link);
	wl_list_remove(&output_mgr_apply.link);
	wl_list_remove(&output_mgr_test.link);
	wl_list_remove(&output_power_mgr_set_mode.link);
	wl_list_remove(&request_activate.link);
	wl_list_remove(&request_cursor.link);
	wl_list_remove(&request_set_psel.link);
	wl_list_remove(&request_set_sel.link);
	wl_list_remove(&request_set_cursor_shape.link);
	wl_list_remove(&request_start_drag.link);
	wl_list_remove(&start_drag.link);
	wl_list_remove(&new_session_lock.link);
	wl_list_remove(&new_foreign_toplevel_capture_request.link);
	wl_list_remove(&new_image_copy_capture_session.link);
#ifdef XWAYLAND
	if (xwayland) {
		wl_list_remove(&new_xwayland_surface.link);
		wl_list_remove(&xwayland_ready.link);
	}
#endif
}

void
closemon(Monitor *m)
{
	/* update selmon if needed and
	 * move closed monitor's clients to the focused one */
	Client *c;
	int i = 0, nmons = wl_list_length(&mons);
	if (!nmons) {
		selmon = NULL;
	} else if (m == selmon) {
		do /* don't switch to disabled mons */
			selmon = wl_container_of(mons.next, selmon, link);
		while (!selmon->wlr_output->enabled && i++ < nmons);

		if (!selmon->wlr_output->enabled)
			selmon = NULL;
	}

	wl_list_for_each(c, &clients, link) {
		if (c->isfloating && c->geom.x > m->m.width)
			resize(c, (struct wlr_box){.x = c->geom.x - m->w.width, .y = c->geom.y,
					.width = c->geom.width, .height = c->geom.height}, 0);
		if (c->mon == m)
			setmon(c, selmon, c->tags);
	}
	focusclient(focustop(selmon), NULL, 1);
	printstatus();
}

void
commitlayersurfacenotify(struct wl_listener *listener, void *data)
{
	LayerSurface *l = wl_container_of(listener, l, surface_commit);
	struct wlr_layer_surface_v1 *layer_surface = l->layer_surface;
	struct wlr_scene_tree *scene_layer = layers[layermap[layer_surface->current.layer]];
	struct wlr_layer_surface_v1_state old_state;

	if (l->layer_surface->initial_commit) {
		client_set_scale(layer_surface->surface, l->mon->wlr_output->scale);

		/* Temporarily set the layer's current state to pending
		 * so that we can easily arrange it */
		old_state = l->layer_surface->current;
		l->layer_surface->current = l->layer_surface->pending;
		arrangelayers(l->mon);
		l->layer_surface->current = old_state;
		return;
	}

	if (layer_surface->current.committed == 0 && l->mapped == layer_surface->surface->mapped)
		return;
	l->mapped = layer_surface->surface->mapped;

	if (scene_layer != l->scene->node.parent) {
		wlr_scene_node_reparent(&l->scene->node, scene_layer);
		wl_list_remove(&l->link);
		wl_list_insert(&l->mon->layers[layer_surface->current.layer], &l->link);
		wlr_scene_node_reparent(&l->popups->node, (layer_surface->current.layer
				< ZWLR_LAYER_SHELL_V1_LAYER_TOP ? layers[LyrTop] : scene_layer));
	}

	arrangelayers(l->mon);
}

void
commitlocksurface(struct wl_listener *listener, void *data)
{
	Monitor *m = wl_container_of(listener, m, commit_lock_surface);

	if (!m->lock_surface->surface->mapped)
		return;

	wl_list_remove(&m->commit_lock_surface.link);
	wl_list_init(&m->commit_lock_surface.link);

	motionnotify(0, NULL, 0, 0, 0, 0);
}

void
commitnotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, commit);

	if (c->surface.xdg->initial_commit) {
		/*
		 * Get the monitor this client will be rendered on
		 * Note that if the user set a rule in which the client is placed on
		 * a different monitor based on its title, this will likely select
		 * a wrong monitor.
		 */
		applyrules(c);
		if (c->mon) {
			client_set_scale(client_surface(c), c->mon->wlr_output->scale);
		}
		setmon(c, NULL, 0); /* Make sure to reapply rules in mapnotify() */

		wlr_xdg_toplevel_set_wm_capabilities(c->surface.xdg->toplevel,
				WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN);
		if (c->decoration)
			requestdecorationmode(&c->set_decoration_mode, c->decoration);
		wlr_xdg_toplevel_set_size(c->surface.xdg->toplevel, 0, 0);
		if (!c->isfloating)
			client_set_tiled(c, WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT |
					WLR_EDGE_RIGHT);
		return;
	}

	transactioncommit(c, c->resize_serial && c->surface.xdg->current.configure_serial
			>= c->resize_serial);

	/* Fast path: skip redundant resize()/applygeom() on normal frame commits when
	 * geometry, size hints, and pending transaction state did not change. */
	{
		struct wlr_xdg_toplevel_state *st = &c->surface.xdg->toplevel->current;
		if (!wlr_box_equal(&c->xdg_geom, &c->surface.xdg->geometry)
				|| c->min_size.width != st->min_width
				|| c->min_size.height != st->min_height
				|| c->max_size.width != st->max_width
				|| c->max_size.height != st->max_height
				|| (!c->resize_serial && !wlr_box_equal(&c->geom, &c->current))) {
			c->xdg_geom = c->surface.xdg->geometry;
			c->min_size.width = st->min_width;
			c->min_size.height = st->min_height;
			c->max_size.width = st->max_width;
			c->max_size.height = st->max_height;
			resize(c, c->geom, (c->isfloating && !c->isfullscreen));
		}
	}
}

void
commitpopup(struct wl_listener *listener, void *data)
{
	PopupListener *pl = wl_container_of(listener, pl, commit);
	struct wlr_surface *surface = data;
	struct wlr_xdg_popup *popup = wlr_xdg_popup_try_from_wlr_surface(surface);
	LayerSurface *l = NULL;
	Client *c = NULL;
	struct wlr_box box;
	int type = -1;

	if (!popup || !popup->base->initial_commit)
		return;

	wl_list_remove(&pl->commit.link);
	wl_list_remove(&pl->destroy.link);
	free(pl);

	type = toplevel_from_wlr_surface(popup->base->surface, &c, &l);
	if (!popup->parent || !popup->parent->data || type < 0)
		return;
	popup->base->surface->data = wlr_scene_xdg_surface_create(
			popup->parent->data, popup->base);
	if ((l && !l->mon) || (c && !c->mon)) {
		wlr_xdg_popup_destroy(popup);
		return;
	}
	box = type == LayerShell ? l->mon->m : c->mon->w;
	box.x -= (type == LayerShell ? l->scene->node.x : c->geom.x - c->surface.xdg->geometry.x);
	box.y -= (type == LayerShell ? l->scene->node.y : c->geom.y - c->surface.xdg->geometry.y);
	wlr_xdg_popup_unconstrain_from_box(popup, &box);
}

void
createdecoration(struct wl_listener *listener, void *data)
{
	struct wlr_xdg_toplevel_decoration_v1 *deco = data;
	Client *c = deco->toplevel->base->data;
	c->decoration = deco;

	LISTEN(&deco->events.request_mode, &c->set_decoration_mode, requestdecorationmode);
	LISTEN(&deco->events.destroy, &c->destroy_decoration, destroydecoration);

	requestdecorationmode(&c->set_decoration_mode, deco);
}

void
createidleinhibitor(struct wl_listener *listener, void *data)
{
	struct wlr_idle_inhibitor_v1 *idle_inhibitor = data;
	struct wl_listener *destroy_listener = ecalloc(1, sizeof(*destroy_listener));

	LISTEN(&idle_inhibitor->events.destroy, destroy_listener, destroyidleinhibitor);
	checkidleinhibitor(NULL);
}

void
createkeyboard(struct wlr_keyboard *keyboard)
{
	/* Set the keymap to match the group keymap */
	wlr_keyboard_set_keymap(keyboard, kb_group->wlr_group->keyboard.keymap);

	/* Add the new keyboard to the group */
	wlr_keyboard_group_add_keyboard(kb_group->wlr_group, keyboard);
}

KeyboardGroup *
createkeyboardgroup(struct xkb_keymap *shared_keymap)
{
	KeyboardGroup *group = ecalloc(1, sizeof(*group));

	group->wlr_group = wlr_keyboard_group_create();
	group->wlr_group->data = group;

	if (shared_keymap) {
		wlr_keyboard_set_keymap(&group->wlr_group->keyboard, shared_keymap);
	} else {
		/* Compile XKB keymap once for the primary keyboard group. */
		struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		struct xkb_keymap *keymap = xkb_keymap_new_from_names(context, &xkb_rules,
				XKB_KEYMAP_COMPILE_NO_FLAGS);
		if (!keymap)
			die("failed to compile keymap");

		wlr_keyboard_set_keymap(&group->wlr_group->keyboard, keymap);
		xkb_keymap_unref(keymap);
		xkb_context_unref(context);
	}

	wlr_keyboard_set_repeat_info(&group->wlr_group->keyboard, repeat_rate, repeat_delay);

	/* Set up listeners for keyboard events */
	LISTEN(&group->wlr_group->keyboard.events.key, &group->key, keypress);
	LISTEN(&group->wlr_group->keyboard.events.modifiers, &group->modifiers, keypressmod);

	group->key_repeat_source = wl_event_loop_add_timer(event_loop, keyrepeat, group);

	/* A seat can only have one keyboard, so assign the primary group as seat keyboard. */
	if (!shared_keymap)
		wlr_seat_set_keyboard(seat, &group->wlr_group->keyboard);
	return group;
}

void
createlayersurface(struct wl_listener *listener, void *data)
{
	struct wlr_layer_surface_v1 *layer_surface = data;
	LayerSurface *l;
	struct wlr_surface *surface = layer_surface->surface;
	struct wlr_scene_tree *scene_layer = layers[layermap[layer_surface->pending.layer]];

	if (!layer_surface->output
			&& !(layer_surface->output = selmon ? selmon->wlr_output : NULL)) {
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}

	l = layer_surface->data = ecalloc(1, sizeof(*l));
	l->type = LayerShell;
	LISTEN(&surface->events.commit, &l->surface_commit, commitlayersurfacenotify);
	LISTEN(&surface->events.unmap, &l->unmap, unmaplayersurfacenotify);
	LISTEN(&layer_surface->events.destroy, &l->destroy, destroylayersurfacenotify);

	l->layer_surface = layer_surface;
	l->mon = layer_surface->output->data;
	l->scene_layer = wlr_scene_layer_surface_v1_create(scene_layer, layer_surface);
	l->scene = l->scene_layer->tree;
	l->popups = surface->data = wlr_scene_tree_create(layer_surface->pending.layer
			< ZWLR_LAYER_SHELL_V1_LAYER_TOP ? layers[LyrTop] : scene_layer);
	l->scene->node.data = l->popups->node.data = l;

	wl_list_insert(&l->mon->layers[layer_surface->pending.layer],&l->link);
	wlr_surface_send_enter(surface, layer_surface->output);
}

void
createlocksurface(struct wl_listener *listener, void *data)
{
	SessionLock *lock = wl_container_of(listener, lock, new_surface);
	struct wlr_session_lock_surface_v1 *lock_surface = data;
	Monitor *m = lock_surface->output->data;
	struct wlr_scene_tree *scene_tree = lock_surface->surface->data
			= wlr_scene_subsurface_tree_create(lock->scene, lock_surface->surface);
	m->lock_surface = lock_surface;

	wlr_scene_node_set_position(&scene_tree->node, m->m.x, m->m.y);
	wlr_session_lock_surface_v1_configure(lock_surface, m->m.width, m->m.height);

	LISTEN(&lock_surface->events.destroy, &m->destroy_lock_surface, destroylocksurface);
	LISTEN(&lock_surface->surface->events.commit, &m->commit_lock_surface, commitlocksurface);

	if (m == selmon)
		client_notify_enter(lock_surface->surface, wlr_seat_get_keyboard(seat));
}

void
createmon(struct wl_listener *listener, void *data)
{
	/* This event is raised by the backend when a new output (aka a display or
	 * monitor) becomes available. */
	struct wlr_output *wlr_output = data;
	const MonitorRule *r;
	size_t i;
	struct wlr_output_state state;
	Monitor *m;

	if (!wlr_output_init_render(wlr_output, alloc, drw))
		return;

	m = wlr_output->data = ecalloc(1, sizeof(*m));
	m->wlr_output = wlr_output;

	wl_list_init(&m->dwl_ipc_outputs);

	for (i = 0; i < LENGTH(m->layers); i++)
		wl_list_init(&m->layers[i]);

	wlr_output_state_init(&state);
	/* Initialize monitor state using configured rules */
	m->tagset[0] = m->tagset[1] = 1;
	r = findmonrule(wlr_output);
	if (r) {
		m->m.x = r->x;
		m->m.y = r->y;
		m->mfact = m->default_mfact = r->mfact;
		m->nmaster = r->nmaster;
		m->lt[0] = r->lt;
		m->lt[1] = &layouts[LENGTH(layouts) > 1 && r->lt != &layouts[1]];
		snprintf(m->ltsymbol, sizeof(m->ltsymbol), "%s", m->lt[m->sellt]->symbol);
		wlr_output_state_set_scale(&state, r->scale);
		wlr_output_state_set_transform(&state, r->rr);
	} else {
		m->m.x = m->m.y = -1;
		m->mfact = m->default_mfact = 0.55f;
		m->nmaster = 1;
		m->lt[0] = &layouts[0];
		m->lt[1] = &layouts[LENGTH(layouts) > 1];
		snprintf(m->ltsymbol, sizeof(m->ltsymbol), "%s", m->lt[m->sellt]->symbol);
	}

	/* Set up event listeners */
	LISTEN(&wlr_output->events.frame, &m->frame, rendermon);
	LISTEN(&wlr_output->events.destroy, &m->destroy, cleanupmon);
	LISTEN(&wlr_output->events.request_state, &m->request_state, requestmonstate);

	/* Some monitors disconnect when they are turned off and reconnect shortly
	 * after, so keep outputs that were turned off disabled. */
	if (!monoff(wlr_output)) {
		wlr_output_state_set_enabled(&state, 1);
		applymonmode(wlr_output, &state, r);
	}
	if (!wlr_output_commit_state(wlr_output, &state) && !monoff(wlr_output)) {
		struct wlr_output_mode *preferred = wlr_output_preferred_mode(wlr_output);
		if (preferred) {
			wlr_output_state_set_mode(&state, preferred);
			wlr_output_commit_state(wlr_output, &state);
		}
	}
	wlr_output_state_finish(&state);

	/* Optional VRR: only applied if the output accepts it, so a monitor
	 * without support is never left in a failed state. */
	if (adaptive_sync == 1 && wlr_output->enabled && wlr_output->adaptive_sync_supported) {
		struct wlr_output_state vrr;
		wlr_output_state_init(&vrr);
		wlr_output_state_set_adaptive_sync_enabled(&vrr, 1);
		if (wlr_output_test_state(wlr_output, &vrr))
			wlr_output_commit_state(wlr_output, &vrr);
		else
			m->vrr_unsupported = 1;
		wlr_output_state_finish(&vrr);
	}

	wl_list_insert(&mons, &m->link);
	printstatus();

	/* The xdg-protocol specifies:
	 *
	 * If the fullscreened surface is not opaque, the compositor must make
	 * sure that other screen content not part of the same surface tree (made
	 * up of subsurfaces, popups or similarly coupled surfaces) are not
	 * visible below the fullscreened surface.
	 *
	 */
	/* updatemons() will resize and set correct position */
	m->fullscreen_bg = wlr_scene_rect_create(layers[LyrFS], 0, 0, fullscreen_bg);
	wlr_scene_node_set_enabled(&m->fullscreen_bg->node, 0);

	/* Adds this to the output layout in the order it was configured.
	 *
	 * The output layout utility automatically adds a wl_output global to the
	 * display, which Wayland clients can see to find out information about the
	 * output (such as DPI, scale factor, manufacturer, etc).
	 */
	m->scene_output = wlr_scene_output_create(scene, wlr_output);

	if (!wlr_output->enabled) {
		updatemons(NULL, NULL);
		return;
	}

	if (m->m.x == -1 && m->m.y == -1)
		wlr_output_layout_add_auto(output_layout, wlr_output);
	else
		wlr_output_layout_add(output_layout, wlr_output, m->m.x, m->m.y);
}

void
createnotify(struct wl_listener *listener, void *data)
{
	/* This event is raised when a client creates a new toplevel (application window). */
	struct wlr_xdg_toplevel *toplevel = data;
	Client *c = NULL;

	/* Allocate a Client for this surface */
	c = toplevel->base->data = ecalloc(1, sizeof(*c));
	c->surface.xdg = toplevel->base;
	c->bw = borderpx;
	wl_list_init(&c->capture_watchers);

	LISTEN(&toplevel->base->surface->events.commit, &c->commit, commitnotify);
	LISTEN(&toplevel->base->surface->events.map, &c->map, mapnotify);
	LISTEN(&toplevel->base->surface->events.unmap, &c->unmap, unmapnotify);
	LISTEN(&toplevel->events.destroy, &c->destroy, destroynotify);
	LISTEN(&toplevel->events.request_fullscreen, &c->fullscreen, fullscreennotify);
	LISTEN(&toplevel->events.request_maximize, &c->maximize, maximizenotify);
	LISTEN(&toplevel->events.set_title, &c->set_title, updatetitle);
}

void
createpointer(struct wlr_pointer *pointer)
{
	struct libinput_device *device;
	if (wlr_input_device_is_libinput(&pointer->base)
			&& (device = wlr_libinput_get_device_handle(&pointer->base))) {

		if (libinput_device_config_tap_get_finger_count(device)) {
			libinput_device_config_tap_set_enabled(device, tap_to_click);
			libinput_device_config_tap_set_drag_enabled(device, tap_and_drag);
			libinput_device_config_tap_set_drag_lock_enabled(device, drag_lock);
			libinput_device_config_tap_set_button_map(device, button_map);
		}

		if (libinput_device_config_scroll_has_natural_scroll(device))
			libinput_device_config_scroll_set_natural_scroll_enabled(device, natural_scrolling);

		if (libinput_device_config_dwt_is_available(device))
			libinput_device_config_dwt_set_enabled(device, disable_while_typing);

		if (libinput_device_config_left_handed_is_available(device))
			libinput_device_config_left_handed_set(device, left_handed);

		if (libinput_device_config_middle_emulation_is_available(device))
			libinput_device_config_middle_emulation_set_enabled(device, middle_button_emulation);

		if (libinput_device_config_scroll_get_methods(device) != LIBINPUT_CONFIG_SCROLL_NO_SCROLL)
			libinput_device_config_scroll_set_method(device, scroll_method);

		if (libinput_device_config_click_get_methods(device) != LIBINPUT_CONFIG_CLICK_METHOD_NONE)
			libinput_device_config_click_set_method(device, click_method);

		if (libinput_device_config_send_events_get_modes(device))
			libinput_device_config_send_events_set_mode(device, send_events_mode);

		if (libinput_device_config_accel_is_available(device)) {
			libinput_device_config_accel_set_profile(device, accel_profile);
			libinput_device_config_accel_set_speed(device, accel_speed);
		}
	}

	wlr_cursor_attach_input_device(cursor, &pointer->base);
}

void
createpointerconstraint(struct wl_listener *listener, void *data)
{
	PointerConstraint *pointer_constraint = ecalloc(1, sizeof(*pointer_constraint));
	pointer_constraint->constraint = data;
	LISTEN(&pointer_constraint->constraint->events.destroy,
			&pointer_constraint->destroy, destroypointerconstraint);
}

void
createpopup(struct wl_listener *listener, void *data)
{
	/* This event is raised when a client (either xdg-shell or layer-shell)
	 * creates a new popup. */
	struct wlr_xdg_popup *popup = data;
	PopupListener *pl = ecalloc(1, sizeof(*pl));
	LISTEN(&popup->base->surface->events.commit, &pl->commit, commitpopup);
	LISTEN(&popup->base->surface->events.destroy, &pl->destroy, destroypopup);
}

void
cursorconstrain(struct wlr_pointer_constraint_v1 *constraint)
{
	if (active_constraint == constraint)
		return;

	if (active_constraint)
		wlr_pointer_constraint_v1_send_deactivated(active_constraint);

	active_constraint = constraint;
	wlr_pointer_constraint_v1_send_activated(constraint);
}

void
cursorframe(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits a frame
	 * event. Frame events are sent after regular pointer events to group
	 * multiple events together. For instance, two axis events may happen at the
	 * same time, in which case a frame event won't be sent in between. */
	/* Notify the client with pointer focus of the frame event. */
	wlr_seat_pointer_notify_frame(seat);
}

void
cursorwarptohint(void)
{
	Client *c = NULL;
	double sx = active_constraint->current.cursor_hint.x;
	double sy = active_constraint->current.cursor_hint.y;

	toplevel_from_wlr_surface(active_constraint->surface, &c, NULL);
	if (c && active_constraint->current.cursor_hint.enabled) {
		wlr_cursor_warp(cursor, NULL, sx + c->geom.x + c->bw, sy + c->geom.y + c->bw);
		wlr_seat_pointer_warp(active_constraint->seat, sx, sy);
	}
}

void
destroydecoration(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, destroy_decoration);
	c->decoration = NULL;

	wl_list_remove(&c->destroy_decoration.link);
	wl_list_remove(&c->set_decoration_mode.link);
}

void
destroydragicon(struct wl_listener *listener, void *data)
{
	/* Focus enter isn't sent during drag, so refocus the focused node. */
	focusclient(focustop(selmon), NULL, 1);
	motionnotify(0, NULL, 0, 0, 0, 0);
	wl_list_remove(&listener->link);
}

void
destroyidleinhibitor(struct wl_listener *listener, void *data)
{
	/* `data` is the wlr_surface of the idle inhibitor being destroyed,
	 * at this point the idle inhibitor is still in the list of the manager */
	checkidleinhibitor(wlr_surface_get_root_surface(data));
	wl_list_remove(&listener->link);
	free(listener);
}

void
destroylayersurfacenotify(struct wl_listener *listener, void *data)
{
	LayerSurface *l = wl_container_of(listener, l, destroy);

	wl_list_remove(&l->link);
	wl_list_remove(&l->destroy.link);
	wl_list_remove(&l->unmap.link);
	wl_list_remove(&l->surface_commit.link);
	if (l->layer_surface && l->layer_surface->surface
			&& l->layer_surface->surface->data == l->popups)
		l->layer_surface->surface->data = NULL;
	wlr_scene_node_destroy(&l->scene->node);
	wlr_scene_node_destroy(&l->popups->node);
	free(l);
}

void
destroylock(SessionLock *lock, int unlock)
{
	wlr_seat_keyboard_notify_clear_focus(seat);
	if ((locked = !unlock))
		goto destroy;

	wlr_scene_node_set_enabled(&locked_bg->node, 0);

	focusclient(focustop(selmon), NULL, 0);
	motionnotify(0, NULL, 0, 0, 0, 0);

destroy:
	wl_list_remove(&lock->new_surface.link);
	wl_list_remove(&lock->unlock.link);
	wl_list_remove(&lock->destroy.link);

	wlr_scene_node_destroy(&lock->scene->node);
	cur_lock = NULL;
	free(lock);
}

void
destroylocksurface(struct wl_listener *listener, void *data)
{
	Monitor *m = wl_container_of(listener, m, destroy_lock_surface);
	struct wlr_session_lock_surface_v1 *surface, *lock_surface = m->lock_surface;

	m->lock_surface = NULL;
	wl_list_remove(&m->destroy_lock_surface.link);
	wl_list_remove(&m->commit_lock_surface.link);

	if (lock_surface->surface != seat->keyboard_state.focused_surface)
		return;

	if (locked && cur_lock && !wl_list_empty(&cur_lock->surfaces)) {
		surface = wl_container_of(cur_lock->surfaces.next, surface, link);
		client_notify_enter(surface->surface, wlr_seat_get_keyboard(seat));
	} else if (!locked) {
		focusclient(focustop(selmon), NULL, 1);
	} else {
		wlr_seat_keyboard_clear_focus(seat);
	}
}

void
destroynotify(struct wl_listener *listener, void *data)
{
	/* Called when the xdg_toplevel is destroyed. */
	Client *c = wl_container_of(listener, c, destroy);
	destroycapture(c);
	wl_list_remove(&c->destroy.link);
	wl_list_remove(&c->set_title.link);
	wl_list_remove(&c->fullscreen.link);
#ifdef XWAYLAND
	if (c->type != XDGShell) {
		wl_list_remove(&c->activate.link);
		wl_list_remove(&c->associate.link);
		wl_list_remove(&c->configure.link);
		wl_list_remove(&c->dissociate.link);
		wl_list_remove(&c->set_geometry.link);
		wl_list_remove(&c->set_hints.link);
	} else
#endif
	{
		wl_list_remove(&c->commit.link);
		wl_list_remove(&c->map.link);
		wl_list_remove(&c->unmap.link);
		wl_list_remove(&c->maximize.link);
		if (c->decoration) {
			wl_list_remove(&c->set_decoration_mode.link);
			wl_list_remove(&c->destroy_decoration.link);
		}
	}
	free(c);
}

void
destroypointerconstraint(struct wl_listener *listener, void *data)
{
	PointerConstraint *pointer_constraint = wl_container_of(listener, pointer_constraint, destroy);

	if (active_constraint == pointer_constraint->constraint) {
		cursorwarptohint();
		active_constraint = NULL;
	}

	wl_list_remove(&pointer_constraint->destroy.link);
	free(pointer_constraint);
}

void
destroypopup(struct wl_listener *listener, void *data)
{
	PopupListener *pl = wl_container_of(listener, pl, destroy);
	wl_list_remove(&pl->commit.link);
	wl_list_remove(&pl->destroy.link);
	free(pl);
}

void
destroysessionlock(struct wl_listener *listener, void *data)
{
	SessionLock *lock = wl_container_of(listener, lock, destroy);
	destroylock(lock, 0);
}

void
destroykeyboardgroup(struct wl_listener *listener, void *data)
{
	KeyboardGroup *group = wl_container_of(listener, group, destroy);
	wl_event_source_remove(group->key_repeat_source);
	wl_list_remove(&group->key.link);
	wl_list_remove(&group->modifiers.link);
	wl_list_remove(&group->destroy.link);
	wlr_keyboard_group_destroy(group->wlr_group);
	free(group);
}

void
dwl_ipc_manager_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *manager_resource = wl_resource_create(client, &zdwl_ipc_manager_v2_interface, version, id);
	size_t i;

	if (!manager_resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(manager_resource, &dwl_manager_implementation, NULL, dwl_ipc_manager_destroy);

	zdwl_ipc_manager_v2_send_tags(manager_resource, TAGCOUNT);

	for (i = 0; i < LENGTH(layouts); i++)
		zdwl_ipc_manager_v2_send_layout(manager_resource, layouts[i].symbol);
}

void
dwl_ipc_manager_destroy(struct wl_resource *resource)
{
	/* No state to destroy */
}

void
dwl_ipc_manager_get_output(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *output)
{
	DwlIpcOutput *ipc_output;
	struct wlr_output *wlr_output = wlr_output_from_resource(output);
	Monitor *monitor = wlr_output ? wlr_output->data : NULL;
	struct wl_resource *output_resource = wl_resource_create(client, &zdwl_ipc_output_v2_interface, wl_resource_get_version(resource), id);
	if (!output_resource) {
		wl_client_post_no_memory(client);
		return;
	}
	if (!monitor) {
		wl_resource_set_implementation(output_resource, &dwl_output_implementation, NULL, dwl_ipc_output_destroy);
		return;
	}

	ipc_output = ecalloc(1, sizeof(*ipc_output));
	ipc_output->resource = output_resource;
	ipc_output->mon = monitor;
	wl_resource_set_implementation(output_resource, &dwl_output_implementation, ipc_output, dwl_ipc_output_destroy);
	wl_list_insert(&monitor->dwl_ipc_outputs, &ipc_output->link);
	ipc_output_count++;
	dwl_ipc_output_printstatus_to(ipc_output);
}

void
dwl_ipc_manager_release(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void
dwl_ipc_output_destroy(struct wl_resource *resource)
{
	DwlIpcOutput *ipc_output = wl_resource_get_user_data(resource);
	if (!ipc_output)
		return;
	wl_list_remove(&ipc_output->link);
	if (ipc_output_count > 0)
		ipc_output_count--;
	free(ipc_output);
}

static void
hash_str128(const char *s, uint64_t *h1, uint64_t *h2, size_t *out_len)
{
	uint64_t a = 14695981039346656037ULL;
	uint64_t b = 1099511628211ULL;
	const unsigned char *p = (const unsigned char *)s;

	while (*p) {
		a = (a ^ *p) * 1099511628211ULL;
		b = (b * 1315423911ULL) ^ ((uint64_t)*p + (a >> 32));
		p++;
	}
	*h1 = a;
	*h2 = b;
	*out_len = (size_t)(p - (const unsigned char *)s);
}

static void
dwl_ipc_compute_state(Monitor *monitor, DwlIpcState *st,
		const char **out_title, const char **out_appid)
{
	Client *c, *focused;
	uint32_t tag;
	const char *title, *appid;

	memset(st, 0, IPC_STATE_SIZE);
	focused = focustop(monitor);
	st->active = monitor == selmon;

	wl_list_for_each(c, &clients, link) {
		uint32_t tags;
		if (c->mon != monitor)
			continue;
		tags = c->tags & TAGMASK;
		while (tags) {
#if defined(__GNUC__) || defined(__clang__)
			tag = (uint32_t)__builtin_ctz(tags);
			tags &= tags - 1u;
#else
			tag = 0;
			while (!(tags & (1u << tag)))
				tag++;
			tags &= ~(1u << tag);
#endif
			st->tags[tag].numclients++;
			if (c == focused)
				st->tags[tag].is_focused_client = 1;
			if (c->isurgent)
				st->tags[tag].state |= ZDWL_IPC_OUTPUT_V2_TAG_STATE_URGENT;
		}
	}
	for (tag = 0; tag < TAGCOUNT; tag++) {
		if ((1u << tag) & monitor->tagset[monitor->seltags])
			st->tags[tag].state |= ZDWL_IPC_OUTPUT_V2_TAG_STATE_ACTIVE;
	}

	title = focused ? client_get_title(focused) : "";
	appid = focused ? client_get_appid(focused) : "";
	hash_str128(title, &st->title_h1, &st->title_h2, &st->title_len);
	hash_str128(appid, &st->appid_h1, &st->appid_h2, &st->appid_len);

	st->layout_idx = (uint32_t)(monitor->lt[monitor->sellt] - layouts);
	memcpy(st->ltsymbol, monitor->ltsymbol, sizeof(st->ltsymbol));
	if (focused) {
		st->fullscreen = focused->isfullscreen;
		st->floating = focused->isfloating;
		st->focused_geom = focused->geom;
	}
	st->valid = 1;
	*out_title = title;
	*out_appid = appid;
}

static void
dwl_ipc_output_send(DwlIpcOutput *ipc_output, const DwlIpcState *st,
		const char *title, const char *appid)
{
	uint32_t tag;
	uint32_t ver = wl_resource_get_version(ipc_output->resource);

	zdwl_ipc_output_v2_send_active(ipc_output->resource, st->active);
	for (tag = 0; tag < TAGCOUNT; tag++) {
		zdwl_ipc_output_v2_send_tag(ipc_output->resource, tag, st->tags[tag].state,
				st->tags[tag].numclients, st->tags[tag].is_focused_client);
	}
	zdwl_ipc_output_v2_send_layout(ipc_output->resource, st->layout_idx);
	zdwl_ipc_output_v2_send_title(ipc_output->resource, title);
	zdwl_ipc_output_v2_send_appid(ipc_output->resource, appid);
	zdwl_ipc_output_v2_send_layout_symbol(ipc_output->resource, st->ltsymbol);
	if (ver >= ZDWL_IPC_OUTPUT_V2_FULLSCREEN_SINCE_VERSION)
		zdwl_ipc_output_v2_send_fullscreen(ipc_output->resource, st->fullscreen);
	if (ver >= ZDWL_IPC_OUTPUT_V2_FLOATING_SINCE_VERSION)
		zdwl_ipc_output_v2_send_floating(ipc_output->resource, st->floating);
	if (ver >= ZDWL_IPC_OUTPUT_V2_FOCUSED_GEOMETRY_SINCE_VERSION) {
		zdwl_ipc_output_v2_send_focused_geometry(ipc_output->resource,
				st->focused_geom.x, st->focused_geom.y,
				st->focused_geom.width, st->focused_geom.height);
	}
	zdwl_ipc_output_v2_send_frame(ipc_output->resource);
}

void
dwl_ipc_output_printstatus(Monitor *monitor)
{
	DwlIpcOutput *ipc_output;
	DwlIpcState st;
	const char *title, *appid;

	if (wl_list_empty(&monitor->dwl_ipc_outputs))
		return;

	dwl_ipc_compute_state(monitor, &st, &title, &appid);
	if (monitor->ipc_cache.valid
			&& memcmp(&monitor->ipc_cache, &st, IPC_STATE_SIZE) == 0)
		return;
	memcpy(&monitor->ipc_cache, &st, IPC_STATE_SIZE);

	wl_list_for_each(ipc_output, &monitor->dwl_ipc_outputs, link)
		dwl_ipc_output_send(ipc_output, &st, title, appid);
}

void
dwl_ipc_output_printstatus_to(DwlIpcOutput *ipc_output)
{
	DwlIpcState st;
	const char *title, *appid;

	dwl_ipc_compute_state(ipc_output->mon, &st, &title, &appid);
	dwl_ipc_output_send(ipc_output, &st, title, appid);
}

void
dwl_ipc_output_set_client_tags(struct wl_client *client, struct wl_resource *resource, uint32_t and_tags, uint32_t xor_tags)
{
	DwlIpcOutput *ipc_output;
	Monitor *monitor;
	Client *selected_client;
	uint32_t newtags = 0;

	ipc_output = wl_resource_get_user_data(resource);
	if (!ipc_output)
		return;

	monitor = ipc_output->mon;
	selected_client = focustop(monitor);
	if (!selected_client)
		return;

	newtags = ((selected_client->tags & and_tags) ^ xor_tags) & TAGMASK;
	if (!newtags)
		return;

	selected_client->tags = newtags;
	if (selmon == monitor)
		focusclient(focustop(monitor), NULL, 1);
	arrange(monitor);
	printstatus();
}

void
dwl_ipc_output_set_layout(struct wl_client *client, struct wl_resource *resource, uint32_t index)
{
	DwlIpcOutput *ipc_output;
	Monitor *monitor;

	ipc_output = wl_resource_get_user_data(resource);
	if (!ipc_output)
		return;

	monitor = ipc_output->mon;
	if (index >= LENGTH(layouts))
		return;
	if ((ptrdiff_t)index != monitor->lt[monitor->sellt] - layouts)
		monitor->sellt ^= 1;

	monitor->lt[monitor->sellt] = &layouts[index];
	arrange(monitor);
	printstatus();
}

void
dwl_ipc_output_set_tags(struct wl_client *client, struct wl_resource *resource, uint32_t tagmask, uint32_t toggle_tagset)
{
	DwlIpcOutput *ipc_output;
	Monitor *monitor;
	uint32_t newtags = tagmask & TAGMASK;

	ipc_output = wl_resource_get_user_data(resource);
	if (!ipc_output)
		return;
	monitor = ipc_output->mon;

	if (!newtags || newtags == monitor->tagset[monitor->seltags])
		return;
	if (toggle_tagset)
		monitor->seltags ^= 1;

	monitor->tagset[monitor->seltags] = newtags;
	if (selmon == monitor)
		focusclient(focustop(monitor), NULL, 1);
	arrange(monitor);
	printstatus();
}

void
dwl_ipc_output_release(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

const MonitorRule *
findmonrule(struct wlr_output *wlr_output)
{
	const MonitorRule *r;

	for (r = monrules; r < END(monrules); r++) {
		if (!r->name || strstr(wlr_output->name, r->name))
			return r;
	}
	return NULL;
}

void
focusclient(Client *c, LayerSurface *l, int lift)
{
	struct wlr_surface *surface, *old = seat->keyboard_state.focused_surface;
	int unused_lx, unused_ly, old_client_type;
	Client *old_c = NULL;
	LayerSurface *old_l = NULL;

	if (locked)
		return;

	/* Raise client in stacking order if requested */
	if (c && lift)
		wlr_scene_node_raise_to_top(&c->scene->node);

	if (c && client_surface(c) == old)
		return;

	if ((old_client_type = toplevel_from_wlr_surface(old, &old_c, &old_l)) == XDGShell) {
		struct wlr_xdg_popup *popup, *tmp;
		wl_list_for_each_safe(popup, tmp, &old_c->surface.xdg->popups, link)
			wlr_xdg_popup_destroy(popup);
	}

	/* Put the new client atop the focus stack and select its monitor */
	if (c && !client_is_unmanaged(c)) {
		Client *prev_top = c->mon ? focustop(c->mon) : NULL;
		wl_list_remove(&c->flink);
		wl_list_insert(&fstack, &c->flink);
		selmon = c->mon;
		c->isurgent = 0;
		if (c->mon && prev_top != c
				&& ((prev_top && prev_top->isfullscreen) || c->isfullscreen))
			transactionschedule();

		/* Don't change border color if there is an exclusive focus or we are
		 * handling a drag operation */
		if (!(old_l && old_l->layer_surface->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE)
				&& !seat->drag)
			client_set_border_color(c, focuscolor);
	}

	/* If an overlay is focused, don't focus or activate the client,
	 * but only update its position in fstack to render its border with focuscolor
	 * and focus it after the overlay is closed. */
	if (!l && old && (!c || client_surface(c) != old)
			&& old_client_type == LayerShell && wlr_scene_node_coords(
				&old_l->scene->node, &unused_lx, &unused_ly)
			&& old_l->layer_surface->current.layer >= ZWLR_LAYER_SHELL_V1_LAYER_TOP
			&& old_l->layer_surface->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE)
		return;

	if (focused_client && focused_client != c && !(c && client_is_unmanaged(c))) {
		struct wlr_surface *s = client_surface(focused_client);
		if (c)
			client_set_border_color(focused_client, bordercolor);
		if (s && s->mapped)
			client_activate_surface(s, 0);
		focused_client = NULL;
	}
	printstatus();

	if (!c && !l) {
		/* With no client, all we have left is to clear focus */
		input_method_relay_set_focus(input_method_relay, NULL);
		wlr_seat_keyboard_notify_clear_focus(seat);
		return;
	}

	surface = c ? client_surface(c) : l->layer_surface->surface;
	input_method_relay_set_focus(input_method_relay, surface);
	client_notify_enter(surface, wlr_seat_get_keyboard(seat));

	if (l)
		return;

	client_activate_surface(surface, 1);
	motionnotify(0, NULL, 0, 0, 0, 0);

	if (!client_is_unmanaged(c))
		focused_client = c;
}

enum { DirLeft, DirRight, DirUp, DirDown, DirNone };

static unsigned int
direction_of_vector(int dx, int dy)
{
	if (dx == 0 && dy == 0)
		return DirNone;
	/* Y-inverted coordinate system: positive dy is down */
	if (llabs((long long)dy) > llabs((long long)dx))
		return dy > 0 ? DirDown : DirUp;
	return dx > 0 ? DirRight : DirLeft;
}

/* Spatial direction, based on focused client position. */
static Client *
client_in_direction(unsigned int dir, int skipfloat)
{
	Client *cf = focustop(selmon), *target = NULL, *c;
	long long best = LLONG_MAX;
	int fx, fy;

	if (dir >= DirNone || !cf || cf->isfullscreen || (skipfloat && cf->isfloating))
		return NULL;

	fx = cf->geom.x + cf->geom.width / 2;
	fy = cf->geom.y + cf->geom.height / 2;

	wl_list_for_each(c, &clients, link) {
		int dx, dy;
		long long d;

		if (c == cf || (skipfloat && c->isfloating) || !VISIBLEON(c, selmon))
			continue;

		dx = c->geom.x + c->geom.width / 2 - fx;
		dy = c->geom.y + c->geom.height / 2 - fy;
		if (direction_of_vector(dx, dy) != dir)
			continue;

		d = (long long)dx * dx + (long long)dy * dy;
		if (d < best) {
			best = d;
			target = c;
		}
	}

	return target;
}

void
focusdir(const Arg *arg)
{
	Client *c = client_in_direction(arg->ui, 0);

	if (c)
		focusclient(c, NULL, 1);
}

/* Swap two nodes of the same list; safe for adjacent nodes. */
static void
list_swap(struct wl_list *a, struct wl_list *b)
{
	struct wl_list *pa = a->prev;

	if (a == b)
		return;
	wl_list_remove(a);
	wl_list_insert(b, a);              /* a directly after b */
	wl_list_remove(b);
	wl_list_insert(pa == b ? a : pa, b);
}

void
swapdir(const Arg *arg)
{
	Client *cfocused, *c = client_in_direction(arg->ui, 1);

	if (!c)
		return;

	cfocused = focustop(selmon);
	list_swap(&cfocused->link, &c->link);
	arrange(selmon);
}

/* We probably should change the name of this: it sounds like it
 * will focus the topmost client of this mon, when actually will
 * only return that client */
Client *
focustop(Monitor *m)
{
	Client *c;
	wl_list_for_each(c, &fstack, flink) {
		if (VISIBLEON(c, m))
			return c;
	}
	return NULL;
}

void
fullscreennotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, fullscreen);
	setfullscreen(c, client_wants_fullscreen(c));
}

void
gpureset(struct wl_listener *listener, void *data)
{
	struct wlr_renderer *old_drw = drw;
	struct wlr_allocator *old_alloc = alloc;
	struct Monitor *m;
	Client *c;
	if (!(drw = wlr_renderer_autocreate(backend)))
		die("couldn't recreate renderer");

	if (!(alloc = wlr_allocator_autocreate(backend, drw)))
		die("couldn't recreate allocator");

	wl_list_remove(&gpu_reset.link);
	wl_signal_add(&drw->events.lost, &gpu_reset);

	wlr_compositor_set_renderer(compositor, drw);

	wl_list_for_each(m, &mons, link) {
		wlr_output_init_render(m->wlr_output, alloc, drw);
	}

	wl_list_for_each(c, &clients, link)
		destroycapture(c);

	wlr_allocator_destroy(old_alloc);
	wlr_renderer_destroy(old_drw);
}

void
handlesig(int signo)
{
	int saved_errno = errno;

	if (signo == SIGCHLD) {
		pid_t pid, *p, *lim;
		while ((pid = waitpid(-1, NULL, WNOHANG)) > 0) {
			if (pid == child_pid)
				child_pid = -1;
			if (!(p = autostart_pids))
				continue;
			lim = &p[autostart_len];

			for (; p < lim; p++) {
				if (*p == pid) {
					*p = -1;
					break;
				}
			}
		}
	} else if (signo == SIGINT || signo == SIGTERM) {
		quit(NULL);
	}

	errno = saved_errno;
}

void
inputdevice(struct wl_listener *listener, void *data)
{
	/* This event is raised by the backend when a new input device becomes
	 * available. */
	struct wlr_input_device *device = data;
	uint32_t caps;

	switch (device->type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		createkeyboard(wlr_keyboard_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_POINTER:
		createpointer(wlr_pointer_from_input_device(device));
		break;
	default:
		/* TODO handle other input device types */
		break;
	}

	/* We need to let the wlr_seat know what our capabilities are, which is
	 * communiciated to the client. In dwl we always have a cursor, even if
	 * there are no pointer devices, so we always include that capability. */
	/* TODO do we actually require a cursor? */
	caps = WL_SEAT_CAPABILITY_POINTER;
	if (!wl_list_empty(&kb_group->wlr_group->devices))
		caps |= WL_SEAT_CAPABILITY_KEYBOARD;
	wlr_seat_set_capabilities(seat, caps);
}

const Key *
keybinding(uint32_t mods, xkb_keysym_t sym)
{
	/*
	 * Here we handle compositor keybindings. This is when the compositor is
	 * processing keys, rather than passing them on to the client for its own
	 * processing.
	 */
	const Key *k;
	for (k = keys; k < END(keys); k++) {
		if (CLEANMASK(mods) == CLEANMASK(k->mod) && sym == k->keysym && k->func)
			return k;
	}
	return NULL;
}

void
keypress(struct wl_listener *listener, void *data)
{
	/* This event is raised when a key is pressed or released. */
	KeyboardGroup *group = wl_container_of(listener, group, key);
	struct wlr_keyboard_key_event *event = data;

	/* Translate libinput keycode -> xkbcommon */
	uint32_t keycode = event->keycode + 8;
	struct wlr_keyboard *kb = &group->wlr_group->keyboard;
	xkb_layout_index_t layout = xkb_state_key_get_layout(kb->xkb_state, keycode);
	int i, handled = 0;

	/* Get the keysyms for level 0 (normal) and level 1 (shifted) */
	for (i = 0; i < 2; i++)
		group->keysyms[i] = keymap_get_one_sym_by_level(kb->keymap, keycode, layout, i);
	group->mods = wlr_keyboard_get_modifiers(&group->wlr_group->keyboard);

	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);

	/* On _press_ if there is no active screen locker,
	 * attempt to process a compositor keybinding. */
	if (!locked && event->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		for (i = 0; i < 2; i++) {
			const Key *key = keybinding(group->mods, group->keysyms[i]);
			if (key) {
				CONSUMED_SET(event->keycode);
				key->func(&key->arg);
				handled = 1;
				break;
			}
		}
	}

	if (handled && group->wlr_group->keyboard.repeat_info.delay > 0)
		wl_event_source_timer_update(group->key_repeat_source,
				group->wlr_group->keyboard.repeat_info.delay);
	else
		wl_event_source_timer_update(group->key_repeat_source, 0);

	if (handled || input_method_keyboard_grab_forward_key(group, event))
		return;

	if (CONSUMED_GET(event->keycode)) {
		if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED)
			CONSUMED_CLEAR(event->keycode);
		return; /* Don't pass to the client the release event of a handled key-press */
	}
	wlr_seat_set_keyboard(seat, &group->wlr_group->keyboard);
	/* Pass unhandled keycodes along to the client. */
	wlr_seat_keyboard_notify_key(seat, event->time_msec,
			event->keycode, event->state);
}

void
keypressmod(struct wl_listener *listener, void *data)
{
	/* This event is raised when a modifier key, such as shift or alt, is
	 * pressed. We simply communicate this to the client. */
	KeyboardGroup *group = wl_container_of(listener, group, modifiers);

	if (input_method_keyboard_grab_forward_modifiers(group))
		return;

	wlr_seat_set_keyboard(seat, &group->wlr_group->keyboard);
	/* Send modifiers to the client. */
	wlr_seat_keyboard_notify_modifiers(seat,
			&group->wlr_group->keyboard.modifiers);
}

int
keyrepeat(void *data)
{
	KeyboardGroup *group = data;
	int i;

	if (locked || group->wlr_group->keyboard.repeat_info.rate <= 0)
		return 0;

	wl_event_source_timer_update(group->key_repeat_source,
			1000 / group->wlr_group->keyboard.repeat_info.rate);

	for (i = 0; i < 2; i++) {
		const Key *key = keybinding(group->mods, group->keysyms[i]);
		if (key) {
			key->func(&key->arg);
			break;
		}
	}

	return 0;
}

void
killclient(const Arg *arg)
{
	Client *sel = focustop(selmon);
	if (sel)
		client_send_close(sel);
}

void
locksession(struct wl_listener *listener, void *data)
{
	struct wlr_session_lock_v1 *session_lock = data;
	SessionLock *lock;
	wlr_scene_node_set_enabled(&locked_bg->node, 1);
	if (cur_lock) {
		wlr_session_lock_v1_destroy(session_lock);
		return;
	}
	lock = session_lock->data = ecalloc(1, sizeof(*lock));
	focusclient(NULL, NULL, 0);

	lock->scene = wlr_scene_tree_create(layers[LyrBlock]);
	cur_lock = lock->lock = session_lock;
	locked = 1;

	/* Cancel any interactive move/resize and take the pointer focus away
	 * from the clients below the lock screen */
	cursor_mode = CurNormal;
	grabc = NULL;
	motionnotify(0, NULL, 0, 0, 0, 0);

	LISTEN(&session_lock->events.new_surface, &lock->new_surface, createlocksurface);
	LISTEN(&session_lock->events.destroy, &lock->destroy, destroysessionlock);
	LISTEN(&session_lock->events.unlock, &lock->unlock, unlocksession);

	wlr_session_lock_v1_send_locked(session_lock);
}

void
mapnotify(struct wl_listener *listener, void *data)
{
	/* Called when the surface is mapped, or ready to display on-screen. */
	Client *p = NULL;
	Client *w, *c = wl_container_of(listener, c, map);
	Monitor *m;
	int i;

	struct wlr_ext_foreign_toplevel_handle_v1_state foreign_toplevel_state = {
		.app_id = client_get_appid(c),
		.title = client_get_title(c),
	};

	/* Create scene tree for this client and its border */
	c->scene = client_surface(c)->data = wlr_scene_tree_create(layers[LyrTile]);
	/* Enabled later by a call to arrange() */
	wlr_scene_node_set_enabled(&c->scene->node, client_is_unmanaged(c));
	c->scene_surface = c->type == XDGShell
			? wlr_scene_xdg_surface_create(c->scene, c->surface.xdg)
			: wlr_scene_subsurface_tree_create(c->scene, client_surface(c));
	c->scene->node.data = c->scene_surface->node.data = c;

	client_get_geometry(c, &c->geom);

	/* Handle unmanaged clients first so we can return prior create borders */
	if (client_is_unmanaged(c)) {
		/* Unmanaged clients always are floating */
		wlr_scene_node_reparent(&c->scene->node, layers[LyrUnmanaged]);
		wlr_scene_node_set_position(&c->scene->node, c->geom.x, c->geom.y);
		if (client_wants_focus(c))
			focusclient(c, NULL, 1);
		goto unset_fullscreen;
	}

	for (i = 0; i < 4; i++) {
		c->border[i] = wlr_scene_rect_create(c->scene, 0, 0,
			c->isurgent ? urgentcolor : bordercolor);
		c->border[i]->node.data = c;
	}

	/* Initialize client geometry with room for border */
	client_set_tiled(c, WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT |
			WLR_EDGE_RIGHT);
	c->geom.width += 2 * c->bw;
	c->geom.height += 2 * c->bw;
	if (client_is_x11(c)) {
		int x = c->geom.x - (int)c->bw, y = c->geom.y - (int)c->bw;
		c->geom.x = c->geom.x < sgeom.x ? x : MAX(x, sgeom.x);
		c->geom.y = c->geom.y < sgeom.y ? y : MAX(y, sgeom.y);
	}

	/* Insert new client beside the focused tiled window (Hyprland-style),
	 * or at the end of the list so existing windows keep their position. */
	{
		Client *sel = focustop(selmon);
		if (sel && !sel->isfloating)
			wl_list_insert(&sel->link, &c->link);
		else
			wl_list_insert(clients.prev, &c->link);
	}
	wl_list_insert(&fstack, &c->flink);

	c->foreign_toplevel_handle = wlr_ext_foreign_toplevel_handle_v1_create(
			foreign_toplevel_list, &foreign_toplevel_state);
	c->foreign_toplevel_handle->data = c;
	/* The screen-capture scene is built lazily in capturerequest(), so
	 * windows nobody is capturing do not keep a second scene graph in sync. */


	/* Set initial monitor, tags, floating status, and focus:
	 * we always consider floating, clients that have parent and thus
	 * we set the same tags and monitor as its parent.
	 * If there is no parent, apply rules */
	if ((p = client_get_parent(c))) {
		c->isfloating = 1;
		setmon(c, p->mon, p->tags);
	} else {
		applyrules(c);
	}
	printstatus();

unset_fullscreen:
	m = c->mon ? c->mon : xytomon(c->geom.x, c->geom.y);
	wl_list_for_each(w, &clients, link) {
		if (w != c && w != p && w->isfullscreen && m == w->mon && (w->tags & c->tags))
			setfullscreen(w, 0);
	}
}

void
maximizenotify(struct wl_listener *listener, void *data)
{
	/* This event is raised when a client would like to maximize itself,
	 * typically because the user clicked on the maximize button on
	 * client-side decorations. dwl doesn't support maximization, but
	 * to conform to xdg-shell protocol we still must send a configure.
	 * Since xdg-shell protocol v5 we should ignore request of unsupported
	 * capabilities, just schedule a empty configure when the client uses <5
	 * protocol version
	 * wlr_xdg_surface_schedule_configure() is used to send an empty reply. */
	Client *c = wl_container_of(listener, c, maximize);
	if (c->surface.xdg->initialized
			&& wl_resource_get_version(c->surface.xdg->toplevel->resource)
					< XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION)
		wlr_xdg_surface_schedule_configure(c->surface.xdg);
}

void
motionabsolute(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits an _absolute_
	 * motion event, from 0..1 on each axis. This happens, for example, when
	 * wlroots is running under a Wayland window rather than KMS+DRM, and you
	 * move the mouse over the window. You could enter the window from any edge,
	 * so we have to warp the mouse there. Also, some hardware emits these events. */
	struct wlr_pointer_motion_absolute_event *event = data;
	double lx, ly, dx, dy;

	if (!event->time_msec) /* this is 0 with virtual pointers */
		wlr_cursor_warp_absolute(cursor, &event->pointer->base, event->x, event->y);

	wlr_cursor_absolute_to_layout_coords(cursor, &event->pointer->base, event->x, event->y, &lx, &ly);
	dx = lx - cursor->x;
	dy = ly - cursor->y;
	motionnotify(event->time_msec, &event->pointer->base, dx, dy, dx, dy);
}

char **
monoff(struct wlr_output *wlr_output)
{
	char **name;
	wl_array_for_each(name, &offmons) {
		if (!strcmp(*name, wlr_output->name))
			return name;
	}
	return NULL;
}

void
motionnotify(uint32_t time, struct wlr_input_device *device, double dx, double dy,
		double dx_unaccel, double dy_unaccel)
{
	int nx, ny;
	double sx = 0, sy = 0, sx_confined, sy_confined;
	Client *c = NULL, *w = NULL;
	LayerSurface *l = NULL, *focusedl = NULL;
	struct wlr_surface *surface = NULL;
	struct wlr_pointer_constraint_v1 *constraint;

	/* time is 0 in internal calls meant to restore pointer focus. */
	if (time) {
		wlr_relative_pointer_manager_v1_send_relative_motion(
				relative_pointer_mgr, seat, (uint64_t)time * 1000,
				dx, dy, dx_unaccel, dy_unaccel);

		if (!wl_list_empty(&pointer_constraints->constraints)) {
			wl_list_for_each(constraint, &pointer_constraints->constraints, link)
				cursorconstrain(constraint);
		}

		if (active_constraint && cursor_mode != CurResize && cursor_mode != CurMove) {
			Client *cc = NULL;
			toplevel_from_wlr_surface(active_constraint->surface, &cc, NULL);
			if (cc && active_constraint->surface == seat->pointer_state.focused_surface) {
				sx = cursor->x - cc->geom.x - cc->bw;
				sy = cursor->y - cc->geom.y - cc->bw;
				if (wlr_region_confine(&active_constraint->region, sx, sy,
						sx + dx, sy + dy, &sx_confined, &sy_confined)) {
					dx = sx_confined - sx;
					dy = sy_confined - sy;
				}

				if (active_constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED)
					return;
			}
		}

		wlr_cursor_move(cursor, device, dx, dy);
		wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);

		/* Update selmon (even while dragging a window); skip layout lookup
		 * when cursor stays inside the current monitor's bounds. */
		if (sloppyfocus && (!selmon
				|| cursor->x < selmon->m.x
				|| cursor->x >= selmon->m.x + selmon->m.width
				|| cursor->y < selmon->m.y
				|| cursor->y >= selmon->m.y + selmon->m.height))
			selmon = xytomon(cursor->x, cursor->y);
	}

	/* Update drag icon's position only during an active drag */
	if (seat->drag)
		wlr_scene_node_set_position(&drag_icon->node, (int)round(cursor->x), (int)round(cursor->y));

	/* Skip scene-graph hit-testing while interactively moving or resizing */
	if (cursor_mode == CurMove) {
		/* Move the grabbed client to the new position. */
		nx = (int)round(cursor->x) - grabcx;
		ny = (int)round(cursor->y) - grabcy;
		if (selmon) {
			if (abs(selmon->w.x - nx) < (int)snap)
				nx = selmon->w.x;
			else if (abs((selmon->w.x + selmon->w.width) - (nx + grabc->geom.width)) < (int)snap)
				nx = selmon->w.x + selmon->w.width - grabc->geom.width;
			if (abs(selmon->w.y - ny) < (int)snap)
				ny = selmon->w.y;
			else if (abs((selmon->w.y + selmon->w.height) - (ny + grabc->geom.height)) < (int)snap)
				ny = selmon->w.y + selmon->w.height - grabc->geom.height;
		}
		resize(grabc, (struct wlr_box){.x = nx, .y = ny,
			.width = grabc->geom.width, .height = grabc->geom.height}, 1);
		return;
	} else if (cursor_mode == CurResize) {
		resize(grabc, (struct wlr_box){.x = grabc->geom.x, .y = grabc->geom.y,
			.width = (int)round(cursor->x) - grabc->geom.x, .height = (int)round(cursor->y) - grabc->geom.y}, 1);
		return;
	}

	/* Find the client under the updated pointer coordinates. */
	xytonode(cursor->x, cursor->y, &surface, &c, &l, &sx, &sy);

	if (cursor_mode == CurPressed && !seat->drag
			&& surface != seat->pointer_state.focused_surface
			&& toplevel_from_wlr_surface(seat->pointer_state.focused_surface, &w, &focusedl) >= 0) {
		c = w;
		surface = seat->pointer_state.focused_surface;
		sx = cursor->x - (focusedl ? focusedl->scene->node.x : w->geom.x);
		sy = cursor->y - (focusedl ? focusedl->scene->node.y : w->geom.y);
	}

	/* If there's no client surface under the cursor, restore the default cursor
	 * image once instead of reloading it on every motion event. */
	if (!surface && !seat->drag && !cursor_is_default) {
		wlr_cursor_set_xcursor(cursor, cursor_mgr, "default");
		cursor_is_default = 1;
	}

	pointerfocus(c, l, surface, sx, sy, time);
}

void
motionrelative(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits a _relative_
	 * pointer motion event (i.e. a delta) */
	struct wlr_pointer_motion_event *event = data;
	/* The cursor doesn't move unless we tell it to. The cursor automatically
	 * handles constraining the motion to the output layout, as well as any
	 * special configuration applied for the specific input device which
	 * generated the event. You can pass NULL for the device if you want to move
	 * the cursor around without any input. */
	motionnotify(event->time_msec, &event->pointer->base, event->delta_x, event->delta_y,
			event->unaccel_dx, event->unaccel_dy);
}

void
moveresize(const Arg *arg)
{
	if (cursor_mode != CurNormal && cursor_mode != CurPressed)
		return;
	xytonode(cursor->x, cursor->y, NULL, &grabc, NULL, NULL, NULL);
	if (!grabc || client_is_unmanaged(grabc) || grabc->isfullscreen)
		return;

	/* Float the window and tell motionnotify to grab it */
	setfloating(grabc, 1);
	switch (cursor_mode = arg->ui) {
	case CurMove:
		grabcx = (int)round(cursor->x) - grabc->geom.x;
		grabcy = (int)round(cursor->y) - grabc->geom.y;
		wlr_cursor_set_xcursor(cursor, cursor_mgr, "all-scroll");
		cursor_is_default = 0;
		break;
	case CurResize:
		/* Doesn't work for X11 output - the next absolute motion event
		 * returns the cursor to where it started */
		wlr_cursor_warp_closest(cursor, NULL,
				grabc->geom.x + grabc->geom.width,
				grabc->geom.y + grabc->geom.height);
		wlr_cursor_set_xcursor(cursor, cursor_mgr, "se-resize");
		cursor_is_default = 0;
		break;
	}
}

void
outputmgrapply(struct wl_listener *listener, void *data)
{
	struct wlr_output_configuration_v1 *config = data;
	outputmgrapplyortest(config, 0);
}

void
outputmgrapplyortest(struct wlr_output_configuration_v1 *config, int test)
{
	/*
	 * Called when a client such as wlr-randr requests a change in output
	 * configuration. This is only one way that the layout can be changed,
	 * so any Monitor information should be updated by updatemons() after an
	 * output_layout.change event, not here.
	 */
	struct wlr_output_configuration_head_v1 *config_head;
	size_t states_len, i;
	struct wlr_output_swapchain_manager swapchain_manager;
	struct wlr_backend_output_state *states =
		wlr_output_configuration_v1_build_state(config, &states_len);
	int ok = 0;

	if (!states) {
		wlr_output_configuration_v1_send_failed(config);
		return;
	}

	wlr_output_swapchain_manager_init(&swapchain_manager, backend);

	ok = wlr_output_swapchain_manager_prepare(&swapchain_manager, states, states_len);
	if (!ok || test)
		goto out;

	for (i = 0; i < states_len; i++) {
		struct wlr_swapchain *swapchain = wlr_output_swapchain_manager_get_swapchain(
				&swapchain_manager, states[i].output);
		if (swapchain && !states[i].output->enabled)
			wlr_output_state_set_buffer(&states[i].base, wlr_swapchain_acquire(swapchain));
	}

	if (!(ok = wlr_backend_commit(backend, states, states_len)))
		goto out;

	wlr_output_swapchain_manager_apply(&swapchain_manager);

	wl_list_for_each(config_head, &config->heads, link) {
		struct wlr_output *wlr_output = config_head->state.output;
		Monitor *m = wlr_output->data;

		/* Ensure displays previously disabled by wlr-output-power-management-v1
		 * are properly handled*/
		m->asleep = 0;
		m->tearing_fails = 0;
		m->vrr_unsupported = 0;
		setmonoff(wlr_output, !config_head->state.enabled);

		/* Don't move monitors if position wouldn't change. This avoids
		 * wlroots marking the output as manually configured.
		 * wlr_output_layout_add does not like disabled outputs */
		if (config_head->state.enabled
				&& (m->m.x != config_head->state.x || m->m.y != config_head->state.y
					|| !wlr_output_layout_get(output_layout, wlr_output))) {
			wlr_output_layout_add(output_layout, wlr_output,
					config_head->state.x, config_head->state.y);
		}
	}

out:
	wlr_output_swapchain_manager_finish(&swapchain_manager);
	for (i = 0; i < states_len; i++)
		wlr_output_state_finish(&states[i].base);

	free(states);

	if (ok)
		wlr_output_configuration_v1_send_succeeded(config);
	else
		wlr_output_configuration_v1_send_failed(config);
	wlr_output_configuration_v1_destroy(config);

	/* https://codeberg.org/dwl/dwl/issues/577 */
	updatemons(NULL, NULL);
}

void
outputmgrtest(struct wl_listener *listener, void *data)
{
	struct wlr_output_configuration_v1 *config = data;
	outputmgrapplyortest(config, 1);
}

void
pointerfocus(Client *c, LayerSurface *l, struct wlr_surface *surface, double sx, double sy,
		uint32_t time)
{
	struct timespec now;

	if (surface != seat->pointer_state.focused_surface && sloppyfocus && time) {
		if (c && (!client_is_unmanaged(c) || client_wants_focus(c))) {
			focusclient(c, NULL, 0);
		} else if (l && l->layer_surface->current.keyboard_interactive) {
			focusclient(NULL, l, 0);
		}
	}

	/* If surface is NULL, clear pointer focus */
	if (!surface) {
		wlr_seat_pointer_notify_clear_focus(seat);
		return;
	}

	if (!time) {
		clock_gettime(CLOCK_MONOTONIC, &now);
		time = now.tv_sec * 1000 + now.tv_nsec / 1000000;
	}

	/* Let the client know that the mouse cursor has entered one
	 * of its surfaces, and make keyboard focus follow if desired.
	 * wlroots makes this a no-op if surface is already focused */
	wlr_seat_pointer_notify_enter(seat, surface, sx, sy);
	wlr_seat_pointer_notify_motion(seat, time, sx, sy);
}

static void
printstatus_flush(void *data)
{
	Monitor *m;

	status_idle = NULL;
	wl_list_for_each(m, &mons, link)
		dwl_ipc_output_printstatus(m);
}

void
printstatus(void)
{
	/* Skip idle scheduling when no IPC client is subscribed, and coalesce
	 * multiple updates within one event-loop iteration. */
	if (ipc_output_count > 0 && !status_idle)
		status_idle = wl_event_loop_add_idle(event_loop, printstatus_flush, NULL);
}

void
powermgrsetmode(struct wl_listener *listener, void *data)
{
	struct wlr_output_power_v1_set_mode_event *event = data;
	struct wlr_output_state state;
	Monitor *m = event->output->data;

	if (!m)
		return;

	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, event->mode);
	/* The output was reconnected while off and was never modeset */
	if (event->mode && !m->wlr_output->current_mode)
		applymonmode(m->wlr_output, &state, findmonrule(m->wlr_output));
	setmonoff(m->wlr_output, !event->mode);
	wlr_output_commit_state(m->wlr_output, &state);
	wlr_output_state_finish(&state);

	m->asleep = !event->mode;
	m->tearing_fails = 0;
	m->vrr_unsupported = 0;
	updatemons(NULL, NULL);
}

void
quit(const Arg *arg)
{
	wl_display_terminate(dpy);
}

static int
client_wants_tearing(Client *c)
{
	struct wlr_surface *s;
	if (locked || !tearing_allowed || !c || !c->isfullscreen)
		return 0;
	if (force_tearing)
		return 1;
	if (!tearing_control_mgr || !(s = client_surface(c)))
		return 0;
	return wlr_tearing_control_manager_v1_surface_hint_from_surface(
			tearing_control_mgr, s) == WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC;
}

void
rendermon(struct wl_listener *listener, void *data)
{
	/* This function is called every time an output is ready to display a frame,
	 * generally at the output's refresh rate (e.g. 60Hz). */
	Monitor *m = wl_container_of(listener, m, frame);
	struct timespec now;
	Client *c = focustop(m);
	int want_tearing, fs_vrr, want_vrr;

	if (!wlr_scene_output_needs_frame(m->scene_output)) {
		return;
	}

	fs_vrr = (!locked && c && c->isfullscreen);
	want_vrr = adaptive_sync == 2 && !m->vrr_unsupported
			&& m->wlr_output->adaptive_sync_supported
			&& (fs_vrr != (m->wlr_output->adaptive_sync_status
				== WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED));
	/* DRM/KMS rejects async tearing flips combined with a VRR property change
	 * in the same atomic commit; apply VRR on the transition frame first. */
	want_tearing = !want_vrr && m->tearing_fails < 3 && client_wants_tearing(c);

	if (want_tearing || want_vrr) {
		struct wlr_output_state pending;
		wlr_output_state_init(&pending);
		if (wlr_scene_output_build_state(m->scene_output, &pending, NULL)) {
			if (want_vrr) {
				wlr_output_state_set_adaptive_sync_enabled(&pending, fs_vrr);
				if (!wlr_output_test_state(m->wlr_output, &pending)) {
					pending.committed &= ~WLR_OUTPUT_STATE_ADAPTIVE_SYNC_ENABLED;
					m->vrr_unsupported = 1;
				}
			}
			if (want_tearing) {
				pending.tearing_page_flip = true;
				if (!wlr_output_test_state(m->wlr_output, &pending)) {
					pending.tearing_page_flip = false;
					m->tearing_fails++;
				} else {
					m->tearing_fails = 0;
				}
			}
			wlr_output_commit_state(m->wlr_output, &pending);
		}
		wlr_output_state_finish(&pending);
	} else {
		wlr_scene_output_commit(m->scene_output, NULL);
	}

	clock_gettime(CLOCK_MONOTONIC, &now);
	wlr_scene_output_send_frame_done(m->scene_output, &now);
}

void
requestdecorationmode(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_decoration_mode);
	if (c->surface.xdg->initialized)
		wlr_xdg_toplevel_decoration_v1_set_mode(c->decoration,
				WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

void
requeststartdrag(struct wl_listener *listener, void *data)
{
	struct wlr_seat_request_start_drag_event *event = data;

	if (wlr_seat_validate_pointer_grab_serial(seat, event->origin,
			event->serial))
		wlr_seat_start_pointer_drag(seat, event->drag, event->serial);
	else
		wlr_data_source_destroy(event->drag->source);
}

void
requestmonstate(struct wl_listener *listener, void *data)
{
	struct wlr_output_event_request_state *event = data;
	Monitor *m = event->output->data;
	if (m) {
		m->tearing_fails = 0;
		m->vrr_unsupported = 0;
	}
	wlr_output_commit_state(event->output, event->state);
	updatemons(NULL, NULL);
}

void
resize(Client *c, struct wlr_box geo, int interact)
{
	struct wlr_box *bbox;
	uint32_t serial;

	if (!c->mon || !client_surface(c)->mapped)
		return;

	bbox = interact ? &sgeom : &c->mon->w;

	client_set_bounds(c, geo.width, geo.height);
	c->geom = geo;
	applybounds(c, bbox);

	/* Keep tiled windows strictly inside the monitor work area even when
	 * many windows shrink slots below a client's min_size hint. */
	if (!interact && !c->isfloating && !c->isfullscreen) {
		int min_dim = 1 + 2 * (int)c->bw;
		if (c->geom.width > bbox->width)
			c->geom.width = MAX(min_dim, bbox->width);
		if (c->geom.height > bbox->height)
			c->geom.height = MAX(min_dim, bbox->height);
		if (c->geom.x + c->geom.width > bbox->x + bbox->width)
			c->geom.x = bbox->x + bbox->width - c->geom.width;
		if (c->geom.y + c->geom.height > bbox->y + bbox->height)
			c->geom.y = bbox->y + bbox->height - c->geom.height;
		if (c->geom.x < bbox->x)
			c->geom.x = bbox->x;
		if (c->geom.y < bbox->y)
			c->geom.y = bbox->y;
	}

	if ((serial = client_set_size(c, c->geom.width - 2 * c->bw,
			c->geom.height - 2 * c->bw)))
		c->resize_serial = serial;

	if (interact || (!c->resize_serial && wlr_box_equal(&c->geom, &c->current))) {
		c->resize_serial = 0;
		applygeom(c);
		return;
	}

	/* Until the transaction is applied, keep showing the current content
	 * instead of buffers with the new size at the old position. */
	if (c->resize_serial) {
		if (!c->snapshot && c->scene->node.enabled
				&& (c->snapshot = snapshot(&c->scene_surface->node, c->scene, c)))
			wlr_scene_node_set_enabled(&c->scene_surface->node, 0);
		/* The scene graph doesn't send frame done events to hidden
		 * surfaces, but the client may be waiting for one to redraw */
		client_send_frame_done(c);
	}
	transactionschedule();
}

void
resizewin(const Arg *arg)
{
	const int *delta;
	Client *sel, *c;
	int dx, dy;

	if (!arg || !arg->v || !selmon)
		return;
	sel = focustop(selmon);
	if (!sel || sel->isfullscreen)
		return;

	delta = arg->v;
	dx = delta[0];
	dy = delta[1];
	if (dx == 0 && dy == 0)
		return;

	/* Floating windows and floating layout resize directly in pixels */
	if (sel->isfloating || !selmon->lt[selmon->sellt]->arrange) {
		struct wlr_box geo = sel->geom;
		geo.width = MAX(1 + 2 * (int)sel->bw, geo.width + dx);
		geo.height = MAX(1 + 2 * (int)sel->bw, geo.height + dy);
		resize(sel, geo, 1);
		return;
	}

	if (selmon->lt[selmon->sellt]->arrange == dwindle) {
		int n = 0, idx = -1, i = 0;
		int oh = (int)gappoh, ov = (int)gappov, ih = (int)gappih, iv = (int)gappiv;
		int nw, nh, horizontal = 1;
		Client *hsplit = NULL, *vsplit = NULL;
		int hspan = 0, vspan = 0;

		wl_list_for_each(c, &clients, link) {
			if (!VISIBLEON(c, selmon) || c->isfloating || c->isfullscreen)
				continue;
			if (c == sel)
				idx = n;
			n++;
		}
		if (idx < 0 || n <= 1)
			return;

		nw = MAX(1, selmon->w.width - 2 * oh);
		nh = MAX(1, selmon->w.height - 2 * ov);

		wl_list_for_each(c, &clients, link) {
			float r;
			if (!VISIBLEON(c, selmon) || c->isfloating || c->isfullscreen)
				continue;
			if (i == n - 1)
				break;
			r = (c->split_ratio >= 0.1f && c->split_ratio <= 0.9f) ? c->split_ratio : 0.5f;
			if (horizontal) {
				int avail = MAX(1, nw - iv);
				int w = MAX(1, (int)roundf((float)avail * r));
				if (i <= idx) {
					hsplit = c;
					hspan = avail;
				}
				nw = MAX(1, nw - w - iv);
			} else {
				int avail = MAX(1, nh - ih);
				int h = MAX(1, (int)roundf((float)avail * r));
				if (i <= idx) {
					vsplit = c;
					vspan = avail;
				}
				nh = MAX(1, nh - h - ih);
			}
			if (i == idx)
				break;
			horizontal = !horizontal;
			i++;
		}

		if (dx != 0 && hsplit && hspan > 0) {
			float r = (hsplit->split_ratio >= 0.1f && hsplit->split_ratio <= 0.9f)
					? hsplit->split_ratio : 0.5f;
			r += (float)dx / (float)hspan;
			hsplit->split_ratio = MAX(0.1f, MIN(0.9f, r));
		}
		if (dy != 0 && vsplit && vspan > 0) {
			float r = (vsplit->split_ratio >= 0.1f && vsplit->split_ratio <= 0.9f)
					? vsplit->split_ratio : 0.5f;
			r += (float)dy / (float)vspan;
			vsplit->split_ratio = MAX(0.1f, MIN(0.9f, r));
		}
		arrange(selmon);
		return;
	}

	if (selmon->lt[selmon->sellt]->arrange == tile) {
		int n = 0, idx = -1;
		wl_list_for_each(c, &clients, link) {
			if (!VISIBLEON(c, selmon) || c->isfloating || c->isfullscreen)
				continue;
			if (c == sel)
				idx = n;
			n++;
		}
		if (idx < 0 || n <= 1)
			return;

		if (dx != 0 && selmon->nmaster > 0 && n > selmon->nmaster) {
			int avail = MAX(1, selmon->w.width - 2 * (int)gappoh - (int)gappiv);
			float f = selmon->mfact + (float)dx / (float)avail;
			selmon->mfact = MAX(0.1f, MIN(0.9f, f));
		}
		if (dy != 0) {
			int in_master = idx < selmon->nmaster;
			int col_start = in_master ? 0 : selmon->nmaster;
			int col_end = in_master ? MIN(n, selmon->nmaster) : n;
			int col_n = col_end - col_start;
			int col_pos = idx - col_start;
			if (col_n > 1) {
				int avail = MAX(1, selmon->w.height - 2 * (int)gappov - (int)gappih * (col_n - 1));
				Client *prev = NULL, *next = NULL, *top, *bot;
				float total_cf = 0.0f;
				int i = 0;

				wl_list_for_each(c, &clients, link) {
					if (!VISIBLEON(c, selmon) || c->isfloating || c->isfullscreen)
						continue;
					if (i >= col_start && i < col_end) {
						total_cf += c->cfact > 0.0f ? c->cfact : 1.0f;
						if (i == idx - 1)
							prev = c;
						else if (i == idx + 1)
							next = c;
					}
					i++;
				}

				/* Move the divider above sel (so Up grows sel, Down shrinks sel),
				 * or below sel when sel is the topmost window in the column. */
				top = (col_pos > 0) ? prev : sel;
				bot = (col_pos > 0) ? sel : next;
				if (top && bot) {
					float tcf = top->cfact > 0.0f ? top->cfact : 1.0f;
					float bcf = bot->cfact > 0.0f ? bot->cfact : 1.0f;
					float step = ((float)dy / (float)avail) * total_cf;
					float new_tcf = MAX(0.2f, MIN(tcf + bcf - 0.2f, tcf + step));
					top->cfact = new_tcf;
					bot->cfact = (tcf + bcf) - new_tcf;
				}
			}
		}
		arrange(selmon);
	}
}

void
run(char *startup_cmd)
{
	/* Add a Unix socket to the Wayland display. */
	const char *socket = wl_display_add_socket_auto(dpy);
	if (!socket)
		die("startup: display_add_socket_auto");
	setenv("WAYLAND_DISPLAY", socket, 1);

	/* Start the backend. This will enumerate outputs and inputs, become the DRM
	 * master, etc */
	if (!wlr_backend_start(backend))
		die("startup: backend_start");

	/* Now that the socket exists and the backend is started, run the startup command */
	autostartexec();
	if (startup_cmd) {
		if ((child_pid = fork()) < 0)
			die("startup: fork:");
		if (child_pid == 0) {
			close(STDIN_FILENO);
			setsid();
			execl("/bin/sh", "/bin/sh", "-c", startup_cmd, NULL);
			die("startup: execl:");
		}
	}

	/* Mark stdout as non-blocking to avoid the startup script
	 * causing dwl to freeze when a user neither closes stdin
	 * nor consumes standard input in his startup script */

	if (fd_set_nonblock(STDOUT_FILENO) < 0)
		close(STDOUT_FILENO);

	printstatus();

	/* At this point the outputs are initialized, choose initial selmon based on
	 * cursor position, and set default cursor image */
	selmon = xytomon(cursor->x, cursor->y);

	/* TODO hack to get cursor to display in its initial location (100, 100)
	 * instead of (0, 0) and then jumping. Still may not be fully
	 * initialized, as the image/coordinates are not transformed for the
	 * monitor when displayed here */
	wlr_cursor_warp_closest(cursor, NULL, cursor->x, cursor->y);
	wlr_cursor_set_xcursor(cursor, cursor_mgr, "default");
	cursor_is_default = 1;

	/* Run the Wayland event loop. This does not return until you exit the
	 * compositor. Starting the backend rigged up all of the necessary event
	 * loop configuration to listen to libinput events, DRM events, generate
	 * frame events at the refresh rate, and so on. */
	wl_display_run(dpy);
}

void
setcursor(struct wl_listener *listener, void *data)
{
	/* This event is raised by the seat when a client provides a cursor image */
	struct wlr_seat_pointer_request_set_cursor_event *event = data;
	/* If we're "grabbing" the cursor, don't use the client's image, we will
	 * restore it after "grabbing" sending a leave event, followed by a enter
	 * event, which will result in the client requesting set the cursor surface */
	if (cursor_mode != CurNormal && cursor_mode != CurPressed)
		return;
	/* This can be sent by any client, so we check to make sure this one
	 * actually has pointer focus first. If so, we can tell the cursor to
	 * use the provided surface as the cursor image. It will set the
	 * hardware cursor on the output that it's currently on and continue to
	 * do so as the cursor moves between outputs. */
	if (event->seat_client == seat->pointer_state.focused_client) {
		wlr_cursor_set_surface(cursor, event->surface,
				event->hotspot_x, event->hotspot_y);
		cursor_is_default = 0;
	}
}

void
setcursorshape(struct wl_listener *listener, void *data)
{
	struct wlr_cursor_shape_manager_v1_request_set_shape_event *event = data;
	if (cursor_mode != CurNormal && cursor_mode != CurPressed)
		return;
	/* This can be sent by any client, so we check to make sure this one
	 * actually has pointer focus first. If so, we can tell the cursor to
	 * use the provided cursor shape. */
	if (event->seat_client == seat->pointer_state.focused_client) {
		wlr_cursor_set_xcursor(cursor, cursor_mgr,
				wlr_cursor_shape_v1_name(event->shape));
		cursor_is_default = (event->shape == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
	}
}

void
setfloating(Client *c, int floating)
{
	c->isfloating = floating;
	if (floating) {
		c->split_ratio = 0.0f;
		c->cfact = 0.0f;
	}
	/* If in floating layout do not change the client's layer */
	if (!c->mon || !client_surface(c)->mapped || !c->mon->lt[c->mon->sellt]->arrange)
		return;
	arrange(c->mon);
	printstatus();
}

void
setfullscreen(Client *c, int fullscreen)
{
	c->isfullscreen = fullscreen;
	if (!c->mon || !client_surface(c)->mapped)
		return;
	c->bw = fullscreen ? 0 : borderpx;
	client_set_fullscreen(c, fullscreen);

	if (fullscreen) {
		c->prev = c->geom;
		resize(c, c->mon->m, 0);
	} else if (c->isfloating || !c->mon->lt[c->mon->sellt]->arrange || !VISIBLEON(c, c->mon)) {
		/* restore previous size instead of arrange for floating windows since
		 * client positions are set by the user and cannot be recalculated */
		resize(c, c->prev, 0);
	}
	arrange(c->mon);
	printstatus();
}

void
setlayout(const Arg *arg)
{
	if (!selmon)
		return;
	if (!arg || !arg->v) {
		size_t n = LENGTH(layouts);
		ptrdiff_t cur = selmon->lt[selmon->sellt] - layouts;
		if (cur < 0 || (size_t)cur >= n)
			cur = 0;
		selmon->sellt ^= 1;
		selmon->lt[selmon->sellt] = &layouts[((size_t)cur + 1) % n];
	} else {
		if (arg->v != selmon->lt[selmon->sellt])
			selmon->sellt ^= 1;
		selmon->lt[selmon->sellt] = (const Layout *)arg->v;
	}
	snprintf(selmon->ltsymbol, sizeof(selmon->ltsymbol), "%s", selmon->lt[selmon->sellt]->symbol);
	arrange(selmon);
	printstatus();
}

void
setmon(Client *c, Monitor *m, uint32_t newtags)
{
	Monitor *oldmon = c->mon;

	if (oldmon == m)
		return;
	c->mon = m;
	c->prev = c->geom;
	c->split_ratio = 0.0f;
	c->cfact = 0.0f;

	/* Scene graph sends surface leave/enter events on move and resize */
	if (oldmon)
		arrange(oldmon);
	if (m) {
		c->tags = newtags ? newtags : m->tagset[m->seltags]; /* assign tags of target monitor */
		c->prev.x = (m->w.width - c->prev.width) / 2 + m->w.x;
		c->prev.y = (m->w.height - c->prev.height) / 2 + m->w.y;
		setfullscreen(c, c->isfullscreen); /* This will call arrange(c->mon) and printstatus() */
	}
	focusclient(focustop(selmon), NULL, 1);
}

void
setmonoff(struct wlr_output *wlr_output, int off)
{
	char **name = monoff(wlr_output), **last;

	if (off && !name && (name = wl_array_add(&offmons, sizeof(*name)))) {
		if (!(*name = strdup(wlr_output->name)))
			offmons.size -= sizeof(*name);
	} else if (!off && name) {
		free(*name);
		last = (char **)((char *)offmons.data + offmons.size) - 1;
		*name = *last;
		offmons.size -= sizeof(*name);
	}
}

void
setpsel(struct wl_listener *listener, void *data)
{
	/* This event is raised by the seat when a client wants to set the selection,
	 * usually when the user copies something. wlroots allows compositors to
	 * ignore such requests if they so choose, but in dwl we always honor them
	 */
	struct wlr_seat_request_set_primary_selection_event *event = data;
	wlr_seat_set_primary_selection(seat, event->source, event->serial);
}

void
setsel(struct wl_listener *listener, void *data)
{
	/* This event is raised by the seat when a client wants to set the selection,
	 * usually when the user copies something. wlroots allows compositors to
	 * ignore such requests if they so choose, but in dwl we always honor them
	 */
	struct wlr_seat_request_set_selection_event *event = data;
	wlr_seat_set_selection(seat, event->source, event->serial);
}

void
setup(void)
{
	int drm_fd, i, sig[] = {SIGCHLD, SIGINT, SIGTERM};
	struct sigaction sa = {.sa_flags = SA_RESTART, .sa_handler = handlesig};
	struct sigaction sa_ign = {.sa_handler = SIG_IGN};
	sigemptyset(&sa.sa_mask);
	sigemptyset(&sa_ign.sa_mask);

	for (i = 0; i < (int)LENGTH(sig); i++)
		sigaction(sig[i], &sa, NULL);
	sigaction(SIGPIPE, &sa_ign, NULL);


	wlr_log_init(log_level, NULL);

	/* The Wayland display is managed by libwayland. It handles accepting
	 * clients from the Unix socket, managing Wayland globals, and so on. */
	dpy = wl_display_create();
	event_loop = wl_display_get_event_loop(dpy);

	/* The backend is a wlroots feature which abstracts the underlying input and
	 * output hardware. The autocreate option will choose the most suitable
	 * backend based on the current environment, such as opening an X11 window
	 * if an X11 server is running. */
	if (!(backend = wlr_backend_autocreate(event_loop, &session)))
		die("couldn't create backend");

	/* Initialize the scene graph used to lay out windows */
	scene = wlr_scene_create();
	root_bg = wlr_scene_rect_create(&scene->tree, 0, 0, rootcolor);
	for (i = 0; i < NUM_LAYERS; i++)
		layers[i] = wlr_scene_tree_create(&scene->tree);
	drag_icon = wlr_scene_tree_create(&scene->tree);
	wlr_scene_node_place_below(&drag_icon->node, &layers[LyrBlock]->node);

	/* Autocreates a renderer, either Pixman, GLES2 or Vulkan for us. The user
	 * can also specify a renderer using the WLR_RENDERER env var.
	 * The renderer is responsible for defining the various pixel formats it
	 * supports for shared memory, this configures that for clients. */
	if (!(drw = wlr_renderer_autocreate(backend)))
		die("couldn't create renderer");
	wl_signal_add(&drw->events.lost, &gpu_reset);

	/* Create shm, drm and linux_dmabuf interfaces by ourselves.
	 * The simplest way is to call:
	 *      wlr_renderer_init_wl_display(drw);
	 * but we need to create the linux_dmabuf interface manually to integrate it
	 * with wlr_scene. */
	wlr_renderer_init_wl_shm(drw, dpy);

	if (wlr_renderer_get_texture_formats(drw, WLR_BUFFER_CAP_DMABUF)) {
		wlr_scene_set_linux_dmabuf_v1(scene,
				wlr_linux_dmabuf_v1_create_with_renderer(dpy, 5, drw));
	}

	if ((drm_fd = wlr_renderer_get_drm_fd(drw)) >= 0 && drw->features.timeline
			&& backend->features.timeline)
		wlr_linux_drm_syncobj_manager_v1_create(dpy, 1, drm_fd);

	/* Autocreates an allocator for us.
	 * The allocator is the bridge between the renderer and the backend. It
	 * handles the buffer creation, allowing wlroots to render onto the
	 * screen */
	if (!(alloc = wlr_allocator_autocreate(backend, drw)))
		die("couldn't create allocator");

	/* This creates some hands-off wlroots interfaces. The compositor is
	 * necessary for clients to allocate surfaces and the data device manager
	 * handles the clipboard. Each of these wlroots interfaces has room for you
	 * to dig your fingers in and play with their behavior if you want. Note that
	 * the clients cannot set the selection directly without compositor approval,
	 * see the setsel() function. */
	compositor = wlr_compositor_create(dpy, 6, drw);
	wlr_subcompositor_create(dpy);
	wlr_data_device_manager_create(dpy);
	wlr_screencopy_manager_v1_create(dpy);
	image_copy_capture_mgr = wlr_ext_image_copy_capture_manager_v1_create(dpy, 1);
	wl_signal_add(&image_copy_capture_mgr->events.new_session,
			&new_image_copy_capture_session);
	wlr_ext_output_image_capture_source_manager_v1_create(dpy, 1);
	wlr_data_control_manager_v1_create(dpy);
	wlr_ext_data_control_manager_v1_create(dpy, 1);
	wlr_primary_selection_v1_device_manager_create(dpy);
	wlr_viewporter_create(dpy);
	wlr_single_pixel_buffer_manager_v1_create(dpy);
	wlr_fractional_scale_manager_v1_create(dpy, 1);
	wlr_presentation_create(dpy, backend, 2);
	wlr_alpha_modifier_v1_create(dpy);

	/* Initializes the interface used to implement urgency hints */
	activation = wlr_xdg_activation_v1_create(dpy);
	wl_signal_add(&activation->events.request_activate, &request_activate);

	wlr_scene_set_gamma_control_manager_v1(scene, wlr_gamma_control_manager_v1_create(dpy));

	power_mgr = wlr_output_power_manager_v1_create(dpy);
	wl_signal_add(&power_mgr->events.set_mode, &output_power_mgr_set_mode);

	if (tearing_allowed)
		tearing_control_mgr = wlr_tearing_control_manager_v1_create(dpy, 1);

	/* Creates an output layout, which is a wlroots utility for working with an
	 * arrangement of screens in a physical layout. */
	output_layout = wlr_output_layout_create(dpy);
	wl_signal_add(&output_layout->events.change, &layout_change);

    wlr_xdg_output_manager_v1_create(dpy, output_layout);

	/* Configure a listener to be notified when new outputs are available on the
	 * backend. */
	wl_list_init(&mons);
	wl_signal_add(&backend->events.new_output, &new_output);

	/* Set up our client lists, the xdg-shell and the layer-shell. The xdg-shell is a
	 * Wayland protocol which is used for application windows. For more
	 * detail on shells, refer to the article:
	 *
	 * https://drewdevault.com/2018/07/29/Wayland-shells.html
	 */
	wl_list_init(&clients);
	wl_list_init(&fstack);

	transaction_timer = wl_event_loop_add_timer(event_loop, transactiontimeout, NULL);
	wl_array_init(&ghosts);
	wl_array_init(&offmons);

	xdg_shell = wlr_xdg_shell_create(dpy, 6);
	wl_signal_add(&xdg_shell->events.new_toplevel, &new_xdg_toplevel);
	wl_signal_add(&xdg_shell->events.new_popup, &new_xdg_popup);

	layer_shell = wlr_layer_shell_v1_create(dpy, 4);
	wl_signal_add(&layer_shell->events.new_surface, &new_layer_surface);

	idle_notifier = wlr_idle_notifier_v1_create(dpy);

	idle_inhibit_mgr = wlr_idle_inhibit_v1_create(dpy);
	wl_signal_add(&idle_inhibit_mgr->events.new_inhibitor, &new_idle_inhibitor);

	session_lock_mgr = wlr_session_lock_manager_v1_create(dpy);
	wl_signal_add(&session_lock_mgr->events.new_lock, &new_session_lock);
	locked_bg = wlr_scene_rect_create(layers[LyrBlock], sgeom.width, sgeom.height,
			(float [4]){0.1f, 0.1f, 0.1f, 1.0f});
	wlr_scene_node_set_enabled(&locked_bg->node, 0);

	foreign_toplevel_list = wlr_ext_foreign_toplevel_list_v1_create(dpy,1);
	ext_foreign_toplevel_image_capture_source_manager_v1 =
            wlr_ext_foreign_toplevel_image_capture_source_manager_v1_create(dpy, 1);
	wl_signal_add(&ext_foreign_toplevel_image_capture_source_manager_v1->events.new_request,
			&new_foreign_toplevel_capture_request);

	/* Use xdg-decoration to negotiate server-side decorations */
	xdg_decoration_mgr = wlr_xdg_decoration_manager_v1_create(dpy);
	wl_signal_add(&xdg_decoration_mgr->events.new_toplevel_decoration, &new_xdg_decoration);

	pointer_constraints = wlr_pointer_constraints_v1_create(dpy);
	wl_signal_add(&pointer_constraints->events.new_constraint, &new_pointer_constraint);

	relative_pointer_mgr = wlr_relative_pointer_manager_v1_create(dpy);

	/*
	 * Creates a cursor, which is a wlroots utility for tracking the cursor
	 * image shown on screen.
	 */
	cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(cursor, output_layout);

	/* Creates an xcursor manager, another wlroots utility which loads up
	 * Xcursor themes to source cursor images from and makes sure that cursor
	 * images are available at all scale factors on the screen (necessary for
	 * HiDPI support). Scaled cursors will be loaded with each output. */
	cursor_mgr = wlr_xcursor_manager_create(NULL, 24);
	setenv("XCURSOR_SIZE", "24", 1);

	/*
	 * wlr_cursor *only* displays an image on screen. It does not move around
	 * when the pointer moves. However, we can attach input devices to it, and
	 * it will generate aggregate events for all of them. In these events, we
	 * can choose how we want to process them, forwarding them to clients and
	 * moving the cursor around. More detail on this process is described in
	 * https://drewdevault.com/2018/07/17/Input-handling-in-wlroots.html
	 *
	 * And more comments are sprinkled throughout the notify functions above.
	 */
	wl_signal_add(&cursor->events.motion, &cursor_motion);
	wl_signal_add(&cursor->events.motion_absolute, &cursor_motion_absolute);
	wl_signal_add(&cursor->events.button, &cursor_button);
	wl_signal_add(&cursor->events.axis, &cursor_axis);
	wl_signal_add(&cursor->events.frame, &cursor_frame);

	cursor_shape_mgr = wlr_cursor_shape_manager_v1_create(dpy, 1);
	wl_signal_add(&cursor_shape_mgr->events.request_set_shape, &request_set_cursor_shape);

	/*
	 * Configures a seat, which is a single "seat" at which a user sits and
	 * operates the computer. This conceptually includes up to one keyboard,
	 * pointer, touch, and drawing tablet device. We also rig up a listener to
	 * let us know when new input devices are available on the backend.
	 */
	wl_signal_add(&backend->events.new_input, &new_input_device);
	virtual_keyboard_mgr = wlr_virtual_keyboard_manager_v1_create(dpy);
	wl_signal_add(&virtual_keyboard_mgr->events.new_virtual_keyboard,
			&new_virtual_keyboard);

	seat = wlr_seat_create(dpy, "seat0");
	wl_signal_add(&seat->events.request_set_cursor, &request_cursor);
	wl_signal_add(&seat->events.request_set_selection, &request_set_sel);
	wl_signal_add(&seat->events.request_set_primary_selection, &request_set_psel);
	wl_signal_add(&seat->events.request_start_drag, &request_start_drag);
	wl_signal_add(&seat->events.start_drag, &start_drag);

	kb_group = createkeyboardgroup(NULL);
	wl_list_init(&kb_group->destroy.link);

	output_mgr = wlr_output_manager_v1_create(dpy);
	wl_signal_add(&output_mgr->events.apply, &output_mgr_apply);
	wl_signal_add(&output_mgr->events.test, &output_mgr_test);

	input_method_manager = wlr_input_method_manager_v2_create(dpy);
	text_input_manager = wlr_text_input_manager_v3_create(dpy);
	input_method_relay = input_method_relay_create();

	wl_global_create(dpy, &zdwl_ipc_manager_v2_interface, 2, NULL, dwl_ipc_manager_bind);

	/* Make sure XWayland clients don't connect to the parent X server,
	 * e.g when running in the x11 backend or the wayland backend and the
	 * compositor has Xwayland support */
	unsetenv("DISPLAY");
#ifdef XWAYLAND
	/*
	 * Initialise the XWayland X server.
	 * It will be started when the first X client is started.
	 */
	if ((xwayland = wlr_xwayland_create(dpy, compositor, 1))) {
		wl_signal_add(&xwayland->events.ready, &xwayland_ready);
		wl_signal_add(&xwayland->events.new_surface, &new_xwayland_surface);

		setenv("DISPLAY", xwayland->display_name, 1);
	} else {
		fprintf(stderr, "failed to setup XWayland X server, continuing without it\n");
	}
#endif
}

struct wlr_scene_node *
snapshot(struct wlr_scene_node *node, struct wlr_scene_tree *parent, void *data)
{
	/* Copy the visible part of a scene graph subtree, keeping references to
	 * the buffers so that they can be shown after the client changes them */
	struct wlr_scene_node *child, *copy;
	struct wlr_scene_tree *tree;
	struct wlr_scene_rect *rect;
	struct wlr_scene_buffer *src, *buffer;

	if (!node->enabled)
		return NULL;

	switch (node->type) {
	case WLR_SCENE_NODE_TREE:
		tree = wlr_scene_tree_create(parent);
		wl_list_for_each(child, &wlr_scene_tree_from_node(node)->children, link)
			snapshot(child, tree, data);
		copy = &tree->node;
		break;
	case WLR_SCENE_NODE_RECT:
		rect = wlr_scene_rect_from_node(node);
		copy = &wlr_scene_rect_create(parent, rect->width, rect->height, rect->color)->node;
		break;
	case WLR_SCENE_NODE_BUFFER:
		src = wlr_scene_buffer_from_node(node);
		buffer = wlr_scene_buffer_create(parent, NULL);
		wlr_scene_buffer_set_dest_size(buffer, src->dst_width, src->dst_height);
		wlr_scene_buffer_set_opaque_region(buffer, &src->opaque_region);
		wlr_scene_buffer_set_opacity(buffer, src->opacity);
		wlr_scene_buffer_set_filter_mode(buffer, src->filter_mode);
		wlr_scene_buffer_set_transfer_function(buffer, src->transfer_function);
		wlr_scene_buffer_set_primaries(buffer, src->primaries);
		wlr_scene_buffer_set_color_encoding(buffer, src->color_encoding);
		wlr_scene_buffer_set_color_range(buffer, src->color_range);
		wlr_scene_buffer_set_source_box(buffer, &src->src_box);
		wlr_scene_buffer_set_transform(buffer, src->transform);
		wlr_scene_buffer_set_buffer(buffer, src->buffer);
		copy = &buffer->node;
		break;
	default:
		return NULL;
	}

	copy->data = data;
	wlr_scene_node_set_position(copy, node->x, node->y);
	if (node->parent == parent)
		wlr_scene_node_place_above(copy, node);
	return copy;
}

void
spawn(const Arg *arg)
{
	pid_t pid = fork();
	if (pid < 0) {
		perror("dwl: fork");
		return;
	}
	if (pid == 0) {
		int fd;
		if ((fd = open("/dev/null", O_RDWR)) >= 0) {
			dup2(fd, STDIN_FILENO);
			if (fd > STDERR_FILENO)
				close(fd);
		}
		dup2(STDERR_FILENO, STDOUT_FILENO);
		setsid();
		execvp(((char **)arg->v)[0], (char **)arg->v);
		fprintf(stderr, "dwl: execvp %s failed: %s\n",
				((char **)arg->v)[0], strerror(errno));
		_exit(127);
	}
}

void
startdrag(struct wl_listener *listener, void *data)
{
	struct wlr_drag *drag = data;
	if (!drag->icon)
		return;

	drag->icon->data = &wlr_scene_drag_icon_create(drag_icon, drag->icon)->node;
	wl_signal_add(&drag->icon->events.destroy, &drag_icon_destroy);
}

void
tag(const Arg *arg)
{
	Client *sel = focustop(selmon);
	if (!sel || (arg->ui & TAGMASK) == 0)
		return;

	if ((arg->ui & TAGMASK) != sel->tags) {
		sel->split_ratio = 0.0f;
		sel->cfact = 0.0f;
	}
	sel->tags = arg->ui & TAGMASK;
	focusclient(focustop(selmon), NULL, 1);
	arrange(selmon);
	printstatus();
}

void
tile(Monitor *m)
{
	int i, n = 0, mw, my, ty, h, r;
	int oh = (int)gappoh, ov = (int)gappov, ih = (int)gappih, iv = (int)gappiv;
	float mfacts = 0.0f, sfacts = 0.0f;
	Client *c;

	wl_list_for_each(c, &clients, link) {
		if (VISIBLEON(c, m) && !c->isfloating && !c->isfullscreen) {
			float cf = c->cfact > 0.0f ? c->cfact : 1.0f;
			if (n < m->nmaster)
				mfacts += cf;
			else
				sfacts += cf;
			n++;
		}
	}
	if (n <= m->nmaster)
		m->mfact = m->default_mfact;
	if (n == 0)
		return;

	if (smartgaps && n == 1)
		oh = ov = 0; /* outer gaps disabled */

	if (n > m->nmaster)
		mw = m->nmaster ? (int)roundf((float)(m->w.width - 2 * oh - iv) * m->mfact) : 0;
	else
		mw = m->w.width - 2 * oh;

	i = 0;
	my = ty = ov;
	wl_list_for_each(c, &clients, link) {
		float cf;
		if (!VISIBLEON(c, m) || c->isfloating || c->isfullscreen)
			continue;
		if (i < m->nmaster && MIN(n, m->nmaster) == 1)
			c->cfact = 0.0f;
		else if (i >= m->nmaster && n - m->nmaster == 1)
			c->cfact = 0.0f;
		cf = c->cfact > 0.0f ? c->cfact : 1.0f;
		if (i < m->nmaster) {
			r = MIN(n, m->nmaster) - i;
			if (r == 1 || mfacts <= 0.0f)
				h = MAX(1, m->w.height - my - ov);
			else
				h = MAX(1, (int)roundf((float)(m->w.height - my - ov - ih * (r - 1)) * (cf / mfacts)));
			mfacts -= cf;
			resize(c, (struct wlr_box){
				.x = m->w.x + oh,
				.y = m->w.y + my,
				.width = MAX(1, mw),
				.height = h,
			}, 0);
			my += c->geom.height + ih;
		} else {
			int sx = m->nmaster ? m->w.x + oh + mw + iv : m->w.x + oh;
			int sw = m->nmaster ? m->w.width - 2 * oh - mw - iv : m->w.width - 2 * oh;
			r = n - i;
			if (r == 1 || sfacts <= 0.0f)
				h = MAX(1, m->w.height - ty - ov);
			else
				h = MAX(1, (int)roundf((float)(m->w.height - ty - ov - ih * (r - 1)) * (cf / sfacts)));
			sfacts -= cf;
			resize(c, (struct wlr_box){
				.x = sx,
				.y = m->w.y + ty,
				.width = MAX(1, sw),
				.height = h,
			}, 0);
			ty += c->geom.height + ih;
		}
		i++;
	}
}

void
togglefloating(const Arg *arg)
{
	Client *sel = focustop(selmon);
	/* return if fullscreen */
	if (sel && !sel->isfullscreen)
		setfloating(sel, !sel->isfloating);
}

void
togglefullscreen(const Arg *arg)
{
	Client *sel = focustop(selmon);
	if (sel)
		setfullscreen(sel, !sel->isfullscreen);
}

void
toggletag(const Arg *arg)
{
	uint32_t newtags;
	Client *sel = focustop(selmon);
	if (!sel || !(newtags = sel->tags ^ (arg->ui & TAGMASK)))
		return;

	sel->tags = newtags;
	focusclient(focustop(selmon), NULL, 1);
	arrange(selmon);
	printstatus();
}

void
toggleview(const Arg *arg)
{
	uint32_t newtagset;
	if (!(newtagset = selmon ? selmon->tagset[selmon->seltags] ^ (arg->ui & TAGMASK) : 0))
		return;

	selmon->tagset[selmon->seltags] = newtagset;
	focusclient(focustop(selmon), NULL, 1);
	arrange(selmon);
	printstatus();
}

int
client_occluded_by_fullscreen(Client *c)
{
	Client *fs, *p;

	if (!c || !c->mon || fullscreen_bg[3] < 1.0f)
		return 0;
	fs = focustop(c->mon);
	if (!fs || !fs->isfullscreen)
		return 0;
	if (c == fs)
		return 0;
	for (p = client_get_parent(c); p; p = client_get_parent(p)) {
		if (p == fs)
			return 0;
	}
	return 1;
}

void
updatefullscreenlayers(Monitor *m)
{
	Client *fs = focustop(m);
	LayerSurface *l;
	int i, hide_layers;

	if (!m->wlr_output->enabled)
		return;

	wlr_scene_node_set_enabled(&m->fullscreen_bg->node, fs && fs->isfullscreen);
	hide_layers = (fullscreen_bg[3] >= 1.0f && fs && fs->isfullscreen);

	for (i = ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND; i <= ZWLR_LAYER_SHELL_V1_LAYER_TOP; i++) {
		wl_list_for_each(l, &m->layers[i], link) {
			int hide = hide_layers
					&& l->layer_surface->current.keyboard_interactive
						!= ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
			int show = l->mapped && !hide;
			wlr_scene_node_set_enabled(&l->scene->node, show);
			wlr_scene_node_set_enabled(&l->popups->node, show);
		}
	}
}

void
transactionapply(void)
{
	struct wlr_scene_node **ghost;
	Client *c;
	Monitor *m;

	wl_event_source_timer_update(transaction_timer, 0);
	transaction_waiting = 0;

	wl_array_for_each(ghost, &ghosts)
		wlr_scene_node_destroy(*ghost);
	ghosts.size = 0;

	wl_list_for_each(c, &clients, link) {
		int visible;
		c->resize_serial = 0;
		if (!c->mon)
			continue;
		visible = VISIBLEON(c, c->mon) && !client_occluded_by_fullscreen(c);
		if (c->mon->wlr_output->enabled)
			wlr_scene_node_set_enabled(&c->scene->node, visible);
		client_set_suspended(c, !visible && !c->capture_refs);
		applygeom(c);
	}

	wl_list_for_each(m, &mons, link) {
		if (m->wlr_output->enabled)
			updatefullscreenlayers(m);
	}

	motionnotify(0, NULL, 0, 0, 0, 0);
	checkidleinhibitor(NULL);
}

void
transactioncheck(void *data)
{
	Client *c;

	transaction_idle = NULL;

	/* Hidden clients don't have to redraw before the layout is shown */
	wl_list_for_each(c, &clients, link) {
		if (c->resize_serial && VISIBLEON(c, c->mon)
				&& !client_occluded_by_fullscreen(c)
				&& c->mon->wlr_output->enabled) {
			if (!transaction_waiting) {
				/* Don't restart the timer on updates of the pending
				 * layout, so the delay is bounded */
				wl_event_source_timer_update(transaction_timer, TRANSACTION_TIMEOUT);
				transaction_waiting = 1;
			}
			return;
		}
	}

	transactionapply();
}

void
transactioncommit(Client *c, int ready)
{
	if (c->resize_serial && ready) {
		c->resize_serial = 0;
		transactionschedule();
	} else if (c->snapshot) {
		/* This buffer is not shown, let the client draw again */
		client_send_frame_done(c);
	}
}

void
transactionschedule(void)
{
	if (!transaction_idle)
		transaction_idle = wl_event_loop_add_idle(event_loop, transactioncheck, NULL);
}

int
transactiontimeout(void *data)
{
	transactionapply();
	return 0;
}

void
unlocksession(struct wl_listener *listener, void *data)
{
	SessionLock *lock = wl_container_of(listener, lock, unlock);
	destroylock(lock, 1);
}

void
unmaplayersurfacenotify(struct wl_listener *listener, void *data)
{
	LayerSurface *l = wl_container_of(listener, l, unmap);

	l->mapped = 0;
	wlr_scene_node_set_enabled(&l->scene->node, 0);
	if (l->layer_surface->output && (l->mon = l->layer_surface->output->data))
		arrangelayers(l->mon);
	if (l->layer_surface->surface == seat->keyboard_state.focused_surface)
		focusclient(focustop(selmon), NULL, 1);
	motionnotify(0, NULL, 0, 0, 0, 0);
}

void
dwindle(Monitor *m)
{
	int i, n = 0;
	int nx, ny, nw, nh;
	int max_x, max_y, min_w, min_h;
	int horizontal;
	int oh = (int)gappoh, ov = (int)gappov, ih = (int)gappih, iv = (int)gappiv;
	Client *c;

	/* count clients */
	wl_list_for_each(c, &clients, link)
		if (VISIBLEON(c, m) && !c->isfloating && !c->isfullscreen)
			n++;

	if (n == 0)
		return;

	if (smartgaps && n == 1)
		oh = ov = 0; /* outer gaps disabled */

	nx = m->w.x + oh;
	ny = m->w.y + ov;
	max_x = m->w.x + m->w.width - oh;
	max_y = m->w.y + m->w.height - ov;
	nw = MAX(1, max_x - nx);
	nh = MAX(1, max_y - ny);
	min_w = 1 + 2 * (int)borderpx;
	min_h = 1 + 2 * (int)borderpx;

	horizontal = 1; /* toggle split direction */
	i = 0;

	wl_list_for_each(c, &clients, link) {
		float ratio;
		if (!VISIBLEON(c, m) || c->isfloating || c->isfullscreen)
			continue;

		if (i == n - 1)
			c->split_ratio = 0.0f;
		ratio = (c->split_ratio >= 0.1f && c->split_ratio <= 0.9f) ? c->split_ratio : 0.5f;
		if (i == n - 1
				|| (horizontal && nw < 2 * min_w + iv)
				|| (!horizontal && nh < 2 * min_h + ih)) {
			resize(c, (struct wlr_box){nx, ny, MAX(min_w, nw), MAX(min_h, nh)}, 0);
		} else if (horizontal) {
			int avail = nw - iv;
			int w = (int)roundf((float)avail * ratio);
			w = MAX(min_w, MIN(avail - min_w, w));

			resize(c, (struct wlr_box){nx, ny, w, MAX(min_h, nh)}, 0);
			nx += w + iv;
			nw = MAX(min_w, max_x - nx);
		} else {
			int avail = nh - ih;
			int h = (int)roundf((float)avail * ratio);
			h = MAX(min_h, MIN(avail - min_h, h));

			resize(c, (struct wlr_box){nx, ny, MAX(min_w, nw), h}, 0);
			ny += h + ih;
			nh = MAX(min_h, max_y - ny);
		}
		horizontal = !horizontal;
		i++;
	}
}

void
unmapnotify(struct wl_listener *listener, void *data)
{
	/* Called when the surface is unmapped, and should no longer be shown. */
	Client *c = wl_container_of(listener, c, unmap);
	struct wlr_scene_node *ghost, **slot;
	if (c == grabc) {
		cursor_mode = CurNormal;
		grabc = NULL;
	}
	if (c == focused_client)
		focused_client = NULL;

	if (!client_is_unmanaged(c)) {
		/* Keep showing the client until the transaction rearranging the
		 * remaining ones is applied, to not show a gap */
		if ((ghost = snapshot(&c->scene->node, c->scene->node.parent, NULL))) {
			if ((slot = wl_array_add(&ghosts, sizeof(ghost))))
				*slot = ghost;
			else
				wlr_scene_node_destroy(ghost);
			transactionschedule();
		}
		wl_list_remove(&c->link);
		setmon(c, NULL, 0);
		wl_list_remove(&c->flink);
	} else if (client_wants_focus(c)) {
		focusclient(focustop(selmon), NULL, 1);
	}

	if (c->foreign_toplevel_handle) {
		wlr_ext_foreign_toplevel_handle_v1_destroy(c->foreign_toplevel_handle);
		c->foreign_toplevel_handle = NULL;
	}
	destroycapture(c);
	wlr_scene_node_destroy(&c->scene->node);
	client_surface(c)->data = NULL;
	c->snapshot = NULL;
	c->resize_serial = 0;
	c->current = (struct wlr_box){0};
	printstatus();
	motionnotify(0, NULL, 0, 0, 0, 0);
}

void
updatemons(struct wl_listener *listener, void *data)
{
	/*
	 * Called whenever the output layout changes: adding or removing a
	 * monitor, changing an output's mode or position, etc. This is where
	 * the change officially happens and we update geometry, window
	 * positions, focus, and the stored configuration in wlroots'
	 * output-manager implementation.
	 */
	struct wlr_output_configuration_v1 *config
			= wlr_output_configuration_v1_create();
	Client *c;
	struct wlr_output_configuration_head_v1 *config_head;
	Monitor *m;

	/* First remove from the layout the disabled monitors */
	wl_list_for_each(m, &mons, link) {
		if (m->wlr_output->enabled)
			continue;
		config_head = wlr_output_configuration_head_v1_create(config, m->wlr_output);
		config_head->state.enabled = 0;
		if (m->asleep)
			continue;

		/* Remove this output from the layout to avoid cursor enter inside it */
		wlr_output_layout_remove(output_layout, m->wlr_output);
		closemon(m);
		m->m = m->w = (struct wlr_box){0};
	}
	/* Insert outputs that need to */
	wl_list_for_each(m, &mons, link) {
		if (m->wlr_output->enabled
				&& !wlr_output_layout_get(output_layout, m->wlr_output))
			wlr_output_layout_add_auto(output_layout, m->wlr_output);
	}

	/* Now that we update the output layout we can get its box */
	wlr_output_layout_get_box(output_layout, NULL, &sgeom);

	wlr_scene_node_set_position(&root_bg->node, sgeom.x, sgeom.y);
	wlr_scene_rect_set_size(root_bg, sgeom.width, sgeom.height);

	/* Make sure the clients are hidden when dwl is locked */
	wlr_scene_node_set_position(&locked_bg->node, sgeom.x, sgeom.y);
	wlr_scene_rect_set_size(locked_bg, sgeom.width, sgeom.height);

	wl_list_for_each(m, &mons, link) {
		if (!m->wlr_output->enabled)
			continue;
		config_head = wlr_output_configuration_head_v1_create(config, m->wlr_output);

		/* Get the effective monitor geometry to use for surfaces */
		wlr_output_layout_get_box(output_layout, m->wlr_output, &m->m);
		m->w = m->m;
		wlr_scene_output_set_position(m->scene_output, m->m.x, m->m.y);

		wlr_scene_node_set_position(&m->fullscreen_bg->node, m->m.x, m->m.y);
		wlr_scene_rect_set_size(m->fullscreen_bg, m->m.width, m->m.height);

		if (m->lock_surface) {
			struct wlr_scene_tree *scene_tree = m->lock_surface->surface->data;
			wlr_scene_node_set_position(&scene_tree->node, m->m.x, m->m.y);
			wlr_session_lock_surface_v1_configure(m->lock_surface, m->m.width, m->m.height);
		}

		/* Calculate the effective monitor geometry to use for clients */
		arrangelayers(m);
		/* Don't move clients to the left output when plugging monitors */
		arrange(m);
		/* make sure fullscreen clients have the right size */
		if ((c = focustop(m)) && c->isfullscreen)
			resize(c, m->m, 0);

		config_head->state.x = m->m.x;
		config_head->state.y = m->m.y;

		if (!selmon) {
			selmon = m;
		}
	}

	if (selmon && selmon->wlr_output->enabled) {
		wl_list_for_each(c, &clients, link) {
			if (!c->mon && client_surface(c)->mapped)
				setmon(c, selmon, c->tags);
		}
		focusclient(focustop(selmon), NULL, 1);
		if (selmon->lock_surface) {
			client_notify_enter(selmon->lock_surface->surface,
					wlr_seat_get_keyboard(seat));
			client_activate_surface(selmon->lock_surface->surface, 1);
		}
	}

	/* FIXME: figure out why the cursor image is at 0,0 after turning all
	 * the monitors on.
	 * Move the cursor image where it used to be. It does not generate a
	 * wl_pointer.motion event for the clients, it's only the image what it's
	 * at the wrong position after all. */
	wlr_cursor_move(cursor, NULL, 0, 0);

	wlr_output_manager_v1_set_configuration(output_mgr, config);
}

void
updatetitle(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_title);
	if (c == focustop(c->mon))
		printstatus();

	if (c->foreign_toplevel_handle) {
		struct wlr_ext_foreign_toplevel_handle_v1_state foreign_toplevel_state = {
			.app_id = client_get_appid(c),
			.title = client_get_title(c),
		};
		wlr_ext_foreign_toplevel_handle_v1_update_state(c->foreign_toplevel_handle,
				&foreign_toplevel_state);
	}
}

void
urgent(struct wl_listener *listener, void *data)
{
	struct wlr_xdg_activation_v1_request_activate_event *event = data;
	Client *c = NULL;
	toplevel_from_wlr_surface(event->surface, &c, NULL);
	if (!c || c == focustop(selmon))
		return;

	c->isurgent = 1;
	printstatus();

	if (client_surface(c)->mapped)
		client_set_border_color(c, urgentcolor);
}

void
view(const Arg *arg)
{
	if (!selmon || (arg->ui & TAGMASK) == selmon->tagset[selmon->seltags])
		return;
	selmon->seltags ^= 1; /* toggle sel tagset */
	if (arg->ui & TAGMASK)
		selmon->tagset[selmon->seltags] = arg->ui & TAGMASK;
	focusclient(focustop(selmon), NULL, 1);
	arrange(selmon);
	printstatus();
}

void
virtualkeyboard(struct wl_listener *listener, void *data)
{
	struct wlr_virtual_keyboard_v1 *kb = data;
	/* virtual keyboards shouldn't share keyboard group, but can share keymap */
	KeyboardGroup *group = createkeyboardgroup(
			kb_group ? kb_group->wlr_group->keyboard.keymap : NULL);
	group->virtual_keyboard = &kb->keyboard;
	/* Set the keymap to match the group keymap */
	wlr_keyboard_set_keymap(&kb->keyboard, group->wlr_group->keyboard.keymap);
	LISTEN(&kb->keyboard.base.events.destroy, &group->destroy, destroykeyboardgroup);

	/* Add the new keyboard to the group */
	wlr_keyboard_group_add_keyboard(group->wlr_group, &kb->keyboard);
	wlr_seat_set_capabilities(seat, seat->capabilities | WL_SEAT_CAPABILITY_KEYBOARD);
}

Monitor *
xytomon(double x, double y)
{
	struct wlr_output *o = wlr_output_layout_output_at(output_layout, x, y);
	return o ? o->data : NULL;
}

void
xytonode(double x, double y, struct wlr_surface **psurface,
		Client **pc, LayerSurface **pl, double *nx, double *ny)
{
	struct wlr_scene_node *node;
	struct wlr_scene_surface *scene_surface;
	struct wlr_surface *surface = NULL;
	Client *c = NULL;
	int layer;

	for (layer = NUM_LAYERS - 1; !surface && !c && layer >= (locked ? LyrBlock : 0); layer--) {
		if (layer == LyrIMPopup || wl_list_empty(&layers[layer]->children)
				|| !(node = wlr_scene_node_at(&layers[layer]->node, x, y, nx, ny))
				|| node->type != WLR_SCENE_NODE_BUFFER)
			continue;

		if ((scene_surface = wlr_scene_surface_try_from_buffer(
				wlr_scene_buffer_from_node(node))))
			surface = scene_surface->surface;
		else /* snapshot of a client during a transaction */
			c = node->data;
	}

	if (psurface) *psurface = surface;
	if (pc) *pc = c;
	toplevel_from_wlr_surface(surface, pc, pl);
}

#ifdef XWAYLAND
void
activatex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, activate);

	/* Only "managed" windows can be activated */
	if (!client_is_unmanaged(c))
		wlr_xwayland_surface_activate(c->surface.xwayland, 1);
}

void
associatex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, associate);

	LISTEN(&client_surface(c)->events.commit, &c->commit, commitx11);
	LISTEN(&client_surface(c)->events.map, &c->map, mapnotify);
	LISTEN(&client_surface(c)->events.unmap, &c->unmap, unmapnotify);
}

void
commitx11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, commit);
	struct wlr_surface *surface = client_surface(c);

	transactioncommit(c, surface->current.width == c->geom.width - 2 * (int)c->bw
			&& surface->current.height == c->geom.height - 2 * (int)c->bw);
}

void
configurex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, configure);
	struct wlr_xwayland_surface_configure_event *event = data;
	if (!client_surface(c) || !client_surface(c)->mapped
			|| client_is_unmanaged(c)) {
		wlr_xwayland_surface_configure(c->surface.xwayland,
				event->x, event->y, event->width, event->height);
		return;
	}
	if ((c->isfloating && c != grabc) || !c->mon->lt[c->mon->sellt]->arrange) {
		resize(c, (struct wlr_box){.x = event->x - c->bw,
				.y = event->y - c->bw, .width = event->width + c->bw * 2,
				.height = event->height + c->bw * 2}, 0);
	} else {
		arrange(c->mon);
	}
}

void
createnotifyx11(struct wl_listener *listener, void *data)
{
	struct wlr_xwayland_surface *xsurface = data;
	Client *c;

	/* Allocate a Client for this surface */
	c = xsurface->data = ecalloc(1, sizeof(*c));
	c->surface.xwayland = xsurface;
	c->type = X11;
	c->bw = client_is_unmanaged(c) ? 0 : borderpx;
	wl_list_init(&c->capture_watchers);

	/* Listen to the various events it can emit */
	LISTEN(&xsurface->events.associate, &c->associate, associatex11);
	LISTEN(&xsurface->events.destroy, &c->destroy, destroynotify);
	LISTEN(&xsurface->events.dissociate, &c->dissociate, dissociatex11);
	LISTEN(&xsurface->events.request_activate, &c->activate, activatex11);
	LISTEN(&xsurface->events.request_configure, &c->configure, configurex11);
	LISTEN(&xsurface->events.request_fullscreen, &c->fullscreen, fullscreennotify);
	LISTEN(&xsurface->events.set_geometry, &c->set_geometry, setgeometryx11);
	LISTEN(&xsurface->events.set_hints, &c->set_hints, sethints);
	LISTEN(&xsurface->events.set_title, &c->set_title, updatetitle);
}

void
dissociatex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, dissociate);
	wl_list_remove(&c->commit.link);
	wl_list_remove(&c->map.link);
	wl_list_remove(&c->unmap.link);
}

void
setgeometryx11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_geometry);

	if (!client_is_unmanaged(c) || !client_surface(c)
			|| !client_surface(c)->mapped)
		return;

	client_get_geometry(c, &c->geom);
	wlr_scene_node_set_position(&c->scene->node, c->geom.x, c->geom.y);
}

void
sethints(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_hints);
	struct wlr_surface *surface = client_surface(c);
	if (c == focustop(selmon) || !c->surface.xwayland->hints)
		return;

	c->isurgent = xcb_icccm_wm_hints_get_urgency(c->surface.xwayland->hints);
	printstatus();

	if (c->isurgent && surface && surface->mapped)
		client_set_border_color(c, urgentcolor);
}

void
xwaylandready(struct wl_listener *listener, void *data)
{
	struct wlr_xcursor *xcursor;

	/* assign the one and only seat */
	wlr_xwayland_set_seat(xwayland, seat);

	/* Set the default XWayland cursor to match the rest of dwl. */
	if ((xcursor = wlr_xcursor_manager_get_xcursor(cursor_mgr, "default", 1)))
		wlr_xwayland_set_cursor(xwayland, wlr_xcursor_image_get_buffer(xcursor->images[0]),
				xcursor->images[0]->hotspot_x, xcursor->images[0]->hotspot_y);
}
#endif

int
main(int argc, char *argv[])
{
	char *startup_cmd = NULL;
	int c;

	while ((c = getopt(argc, argv, "s:hdv")) != -1) {
		if (c == 's')
			startup_cmd = optarg;
		else if (c == 'd')
			log_level = WLR_DEBUG;
		else if (c == 'v')
			die("dwl " VERSION);
		else
			goto usage;
	}
	if (optind < argc)
		goto usage;

	/* Wayland requires XDG_RUNTIME_DIR for creating its communications socket */
	if (!getenv("XDG_RUNTIME_DIR"))
		die("XDG_RUNTIME_DIR must be set");
	setup();
	run(startup_cmd);
	cleanup();
	return EXIT_SUCCESS;

usage:
	die("Usage: %s [-v] [-d] [-s startup command]", argv[0]);
}
