/* Taken from https://github.com/djpohly/dwl/issues/466 */
#define COLOR(hex)    { (((hex) >> 24) & 0xFF) / 255.0f, \
                        (((hex) >> 16) & 0xFF) / 255.0f, \
                        (((hex) >> 8) & 0xFF) / 255.0f, \
                        ((hex) & 0xFF) / 255.0f }
/* appearance */
static const int sloppyfocus               = 1;  /* focus follows mouse */
static const int bypass_surface_visibility = 0;  /* 1 means idle inhibitors will disable idle tracking even if it's surface isn't visible  */
static const int smartgaps                 = 0;  /* 1 means no outer gap when there is only one window */
static const int monoclegaps               = 0;  /* 1 means outer gaps in monocle layout */
static const unsigned int borderpx         = 2;  /* border pixel of windows */
static const unsigned int gappih           = 3; /* horiz inner gap between windows */
static const unsigned int gappiv           = 3; /* vert inner gap between windows */
static const unsigned int gappoh           = 5; /* horiz outer gap between windows and screen edge */
static const unsigned int gappov           = 5; /* vert outer gap between windows and screen edge */
static const unsigned int snap             = 32; /* snap pixel */
static const int adaptive_sync         = 0;  /* 1 = enable VRR (FreeSync/G-Sync) if the monitor supports it */
static const float rootcolor[]             = COLOR(0x222222ff);
/* This conforms to the xdg-protocol. Set the alpha to zero to restore the old behavior */
static const float fullscreen_bg[]         = {0.0f, 0.0f, 0.0f, 1.0f}; /* You can also use glsl colors */
static const float bordercolor[]           = COLOR(0x444444ff);
static const float focuscolor[]            = COLOR(0xaaaaadad);
static const float urgentcolor[]           = COLOR(0xff0000ff);

/* tagging - TAGCOUNT must be no greater than 31 */
#define TAGCOUNT (9)

/* logging */
static int log_level = WLR_ERROR;

/* Autostart */
static const char *const autostart[] = {
	"sh", "-c", "dbus-update-activation-environment --systemd WAYLAND_DISPLAY DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE && systemctl --user restart xdg-desktop-portal-wlr xdg-desktop-portal-gtk xdg-desktop-portal", NULL,
	"noctalia", NULL,
	NULL /* terminate */
};

static const Rule rules[] = {
	/* app_id             title       tags mask     isfloating   monitor */
	{ "Gimp_EXAMPLE",     NULL,       0,            1,           -1 }, /* Start on currently visible tags floating, not tiled */
	{ "firefox_EXAMPLE",  NULL,       1 << 8,       0,           -1 }, /* Start on ONLY tag "9" */
	{ "org.pulseaudio.pavucontrol",   NULL,       0,            1,           -1 },
	{ "localsend",                    NULL,       0,            1,           -1 },
	{ "org.gnome.baobab",             NULL,       0,            1,           -1 },
	{ "xdg-desktop-portal-gtk",       NULL,       0,            1,           -1 },
	{ "org.ohmydwl.sharepicker",      NULL,       0,            1,           -1 },
    /* default/example rule: can be changed but cannot be eliminated; at least one rule must exist */
};

/* layout(s) */
static const Layout layouts[] = {
	/* symbol     arrange function */
	{ "[D]=",      dwindle },
	{ "[T]=",      tile },
	{ "[M]",      monocle },

};

/* monitors */
/* (x=-1, y=-1) is reserved as an "autoconfigure" monitor position indicator
 * WARNING: negative values other than (-1, -1) cause problems with Xwayland clients due to
 * https://gitlab.freedesktop.org/xorg/xserver/-/issues/899 */
static const MonitorRule monrules[] = {
	/* name        mfact  nmaster scale layout       rotate/reflect              x    y   resx  resy  rate
	 * resx/resy = 0 uses the monitor's preferred resolution;
	 * rate      = 0.0f uses the highest available refresh rate for that resolution (or preferred).
	 * examples:
	{ "eDP-1",    0.55f, 1,      1.5f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL,  0,   0,  1920, 1080, 60.0f  },
	{ "DP-1",     0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  2560, 1440, 144.0f }, */
	{ "HDMI-A-1", 0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL,  0,   0,  1920, 1080, 100.0f  },
	{ NULL,       0.55f, 1,      1.0f, &layouts[0], WL_OUTPUT_TRANSFORM_NORMAL, -1,  -1,  0,    0,    0.0f   },
	/* default monitor rule: can be changed but cannot be eliminated; at least one monitor rule must exist */
};

/* keyboard */
static const struct xkb_rule_names xkb_rules = {
	/* can specify fields: rules, model, layout, variant, options */
	/* example:
	.options = "ctrl:nocaps",
	*/
	.options = NULL,
};

static const int repeat_rate = 25;
static const int repeat_delay = 600;

/* Trackpad */
static const int tap_to_click = 1;
static const int tap_and_drag = 1;
static const int drag_lock = 1;
static const int natural_scrolling = 0;
static const int disable_while_typing = 1;
static const int left_handed = 0;
static const int middle_button_emulation = 0;
/* You can choose between:
LIBINPUT_CONFIG_SCROLL_NO_SCROLL
LIBINPUT_CONFIG_SCROLL_2FG
LIBINPUT_CONFIG_SCROLL_EDGE
LIBINPUT_CONFIG_SCROLL_ON_BUTTON_DOWN
*/
static const enum libinput_config_scroll_method scroll_method = LIBINPUT_CONFIG_SCROLL_2FG;

/* You can choose between:
LIBINPUT_CONFIG_CLICK_METHOD_NONE
LIBINPUT_CONFIG_CLICK_METHOD_BUTTON_AREAS
LIBINPUT_CONFIG_CLICK_METHOD_CLICKFINGER
*/
static const enum libinput_config_click_method click_method = LIBINPUT_CONFIG_CLICK_METHOD_BUTTON_AREAS;

/* You can choose between:
LIBINPUT_CONFIG_SEND_EVENTS_ENABLED
LIBINPUT_CONFIG_SEND_EVENTS_DISABLED
LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE
*/
static const uint32_t send_events_mode = LIBINPUT_CONFIG_SEND_EVENTS_ENABLED;

/* You can choose between:
LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT
LIBINPUT_CONFIG_ACCEL_PROFILE_ADAPTIVE
*/
static const enum libinput_config_accel_profile accel_profile = LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT;
static const double accel_speed = 0.0;

/* You can choose between:
LIBINPUT_CONFIG_TAP_MAP_LRM -- 1/2/3 finger tap maps to left/right/middle
LIBINPUT_CONFIG_TAP_MAP_LMR -- 1/2/3 finger tap maps to left/middle/right
*/
static const enum libinput_config_tap_button_map button_map = LIBINPUT_CONFIG_TAP_MAP_LRM;

/* If you want to use the windows key for MODKEY, use WLR_MODIFIER_LOGO */
#define MODKEY WLR_MODIFIER_LOGO

#define TAGKEYS(KEY, SKEY, TAG) \
	{ MODKEY,                                        KEY, view,       {.ui = 1u << (TAG)} }, \
	{ MODKEY|WLR_MODIFIER_CTRL,                      KEY, toggleview, {.ui = 1u << (TAG)} }, \
	{ MODKEY|WLR_MODIFIER_SHIFT,                     KEY, tag,        {.ui = 1u << (TAG)} }, \
	{ MODKEY|WLR_MODIFIER_CTRL|WLR_MODIFIER_SHIFT,   KEY, toggletag,  {.ui = 1u << (TAG)} }

/* helper for spawning shell commands in the pre dwm-5.0 fashion */
#define SHCMD(cmd) { .v = (const char*[]){ "/bin/sh", "-c", cmd, NULL } }

/* commands */
static const char *termcmd[] = { "foot", NULL };
static const char *browser[] = { "brave-origin", NULL };
static const char *browser_private[] = { "brave-origin", "--incognito", NULL };
static const char *file[] = {"nautilus", NULL };
static const char *menucmd[] = { "noctalia", "msg", "panel-toggle", "launcher", NULL };
static const char *clipboard[] = { "noctalia", "msg", "panel-toggle", "clipboard", NULL };
static const char *power[] = { "noctalia", "msg", "panel-toggle", "session", NULL }; 
static const char *screenshots[] = { "noctalia", "msg", "screenshot-region", NULL };
static const char *wallpaper[] = { "noctalia", "msg", "panel-toggle", "wallpaper", NULL };
static const char *emoji[] = { "noctalia", "msg", "panel-toggle", "launcher", "/emo", NULL };
static const char *bartoggle[] = { "noctalia", "msg", "bar-toggle", NULL };

static const Key keys[] = {
	/* modifier                  key                  function          argument */
    { MODKEY,                    XKB_KEY_space,       spawn,            {.v = menucmd} },
	{ MODKEY,                    XKB_KEY_Return,      spawn,            {.v = termcmd} },
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_f,           spawn,            {.v = file} },
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_Return,      spawn,            {.v = browser} },
	{ MODKEY|WLR_MODIFIER_SHIFT|WLR_MODIFIER_ALT, XKB_KEY_Return, spawn,     {.v = browser_private} },
	{ MODKEY|WLR_MODIFIER_CTRL,  XKB_KEY_v,           spawn,            {.v = clipboard} },
	{ MODKEY,                    XKB_KEY_Escape,      spawn,            {.v = power} }, 
	{ MODKEY|WLR_MODIFIER_CTRL,  XKB_KEY_space,       spawn,            {.v = wallpaper} },
	{ MODKEY|WLR_MODIFIER_CTRL,  XKB_KEY_e,           spawn,            {.v = emoji} },
	{ 0,                         XKB_KEY_Print,       spawn,            {.v = screenshots} },

	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_space,       spawn,            {.v = bartoggle} },
	
	{ MODKEY,                    XKB_KEY_Left,        focusdir,         {.ui = 0} },
	{ MODKEY,                    XKB_KEY_Right,       focusdir,         {.ui = 1} },
	{ MODKEY,                    XKB_KEY_Up,          focusdir,         {.ui = 2} },
	{ MODKEY,                    XKB_KEY_Down,        focusdir,         {.ui = 3} },
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_Left,        swapdir,          {.ui = 0} },
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_Right,       swapdir,          {.ui = 1} },
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_Up,          swapdir,          {.ui = 2} },
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_Down,        swapdir,          {.ui = 3} },
	 
	{ MODKEY,                    XKB_KEY_Tab,         view,             {0} },
	{ MODKEY,                    XKB_KEY_q,           killclient,       {0} },
	
	{ MODKEY,                    XKB_KEY_l,           setlayout,        {0} }, 

	{ MODKEY,                    XKB_KEY_t,           togglefloating,   {0} },
	{ MODKEY,                    XKB_KEY_f,           togglefullscreen, {0} },
	{ MODKEY,                    XKB_KEY_0,           view,             {.ui = ~0} },
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_parenright,  tag,              {.ui = ~0} },
	
	TAGKEYS(          XKB_KEY_1, XKB_KEY_exclam,                        0),
	TAGKEYS(          XKB_KEY_2, XKB_KEY_at,                            1),
	TAGKEYS(          XKB_KEY_3, XKB_KEY_numbersign,                    2),
	TAGKEYS(          XKB_KEY_4, XKB_KEY_dollar,                        3),
	TAGKEYS(          XKB_KEY_5, XKB_KEY_percent,                       4),
	TAGKEYS(          XKB_KEY_6, XKB_KEY_asciicircum,                   5),
	TAGKEYS(          XKB_KEY_7, XKB_KEY_ampersand,                     6),
	TAGKEYS(          XKB_KEY_8, XKB_KEY_asterisk,                      7),
	TAGKEYS(          XKB_KEY_9, XKB_KEY_parenleft,                     8),
	{ MODKEY|WLR_MODIFIER_SHIFT, XKB_KEY_e,           quit,             {0} },

	/* Ctrl-Alt-Backspace and Ctrl-Alt-Fx used to be handled by X server */
	{ WLR_MODIFIER_CTRL|WLR_MODIFIER_ALT,XKB_KEY_BackSpace, quit, {0} },
	/* Ctrl-Alt-Fx is used to switch to another VT, if you don't know what a VT is
	 * do not remove them.
	 */
#define CHVT(n) { WLR_MODIFIER_CTRL|WLR_MODIFIER_ALT,XKB_KEY_F##n, chvt, {.ui = (n)} }
	CHVT(1), CHVT(2), CHVT(3), CHVT(4), CHVT(5), CHVT(6),
	CHVT(7), CHVT(8), CHVT(9), CHVT(10), CHVT(11), CHVT(12),
};

static const Button buttons[] = {
	{ MODKEY, BTN_LEFT,   moveresize,     {.ui = CurMove} },
	{ MODKEY, BTN_MIDDLE, togglefloating, {0} },
	{ MODKEY, BTN_RIGHT,  moveresize,     {.ui = CurResize} },
};

static const Axis axes[] = {
	/* example of volume control:
	{ MODKEY, AxisUp,   spawn, SHCMD("volume-up_EXAMPLE") },
	{ MODKEY, AxisDown, spawn, SHCMD("volume-down_EXAMPLE") }, */
	{ 0, 0, NULL, {0} },
	/* does nothing, but the array cannot be empty */
};
