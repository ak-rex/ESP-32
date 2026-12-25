#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

#define VERSION "0.3"
#define DOOR "cyd-sys-monitor"
#define WINDOW "cyd-sys-monitor-about"
#define RETRY_US 2000000
#define ONLY_ONE "com.ak_rex.CydSysMonitorTray"
#define WATCHER "org.kde.StatusNotifierWatcher"
#define ITEM "org.kde.StatusNotifierItem"
#define ITEM_PATH "/org/ayatana/NotificationItem/cyd_sys_monitor"
#define MENU "com.canonical.dbusmenu"
#define MENU_PATH ITEM_PATH "/Menu"
#define SERVICE "cyd-sys-monitor.service"
#define SYSTEMD "org.freedesktop.systemd1"
#define SYSTEMD_PATH "/org/freedesktop/systemd1"

enum {
	ROOT,
	PAGES,
	PAGE_GAP = PAGES + 3,
	DARK,
	LIGHT,
	MODE_GAP,
	TURNS,
	TURN_GAP = TURNS + 4,
	ABOUT,
	EXIT,
	ENTRIES,
};

static const struct {
	const char *label;
	const char *line;
} s_entry[ENTRIES] = {
	[PAGES] = {"Resources", "G,0"},
	[PAGES + 1] = {"Processes", "G,1"},
	[PAGES + 2] = {"File Systems", "G,2"},
	[DARK] = {"Dark", "L,0"},
	[LIGHT] = {"Light", "L,1"},
	[TURNS] = {"Landscape", "O,0"},
	[TURNS + 1] = {"Portrait", "O,90"},
	[TURNS + 2] = {"Landscape, upside down", "O,180"},
	[TURNS + 3] = {"Portrait, upside down", "O,270"},
	[ABOUT] = {"About", NULL},
	[EXIT] = {"Exit", NULL},
};

static sd_event *s_event;
static sd_event_source *s_retry;
static sd_event_source *s_line;
static sd_bus *s_bus;
static sd_bus *s_system;
static bool s_leaving;
static pid_t s_about;
static int s_door = -1;
static bool s_here;
static int s_page;
static int s_light;
static int s_turn;
static bool s_radio;
static uint32_t s_revision = 1;

static void show(bool here, int page, int light, int turn, bool radio)
{
	if (here == s_here && page == s_page && light == s_light && turn == s_turn && radio == s_radio)
		return;
	s_here = here;
	s_page = page;
	s_light = light;
	s_turn = turn;
	s_radio = radio;
	s_revision++;
	sd_bus_emit_signal(s_bus, ITEM_PATH, ITEM, "NewIcon", NULL);
	sd_bus_emit_signal(s_bus, ITEM_PATH, ITEM, "NewToolTip", NULL);
	sd_bus_emit_signal(s_bus, MENU_PATH, MENU, "LayoutUpdated", "ui", s_revision, ROOT);
}

static void say(const char *line)
{
	if (s_here)
		send(s_door, line, strlen(line), MSG_NOSIGNAL | MSG_DONTWAIT);
}

static void ask(int id)
{
	if (id > ROOT && id < ENTRIES && s_entry[id].line)
		say(s_entry[id].line);
}

static int on_about_closed(sd_event_source *src, const siginfo_t *who, void *data)
{
	(void)data;
	if (who->si_pid == s_about) {
		s_about = 0;
		say("A,0");
	}
	sd_event_source_unref(src);
	return 0;
}

static void open_about(void)
{
	sd_event_source *src;
	sigset_t none;
	pid_t pid;

	if (s_about)
		kill(s_about, SIGTERM);
	pid = fork();
	if (!pid) {
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		prctl(PR_SET_PDEATHSIG, SIGTERM);
		execlp(WINDOW, WINDOW, "cyd-sys-monitor " VERSION, NULL);
		fprintf(stderr, "cyd-sys-monitor-tray: can't open %s: %s\n", WINDOW, strerror(errno));
		_exit(1);
	}
	if (pid < 0 || sd_event_add_child(s_event, &src, pid, WEXITED, on_about_closed, NULL) < 0)
		return;
	s_about = pid;
	say("A,1");
}

static void start_service(void)
{
	sd_bus_error err = SD_BUS_ERROR_NULL;
	sd_bus *bus = NULL;

	if (sd_bus_open_system(&bus) >= 0 &&
		sd_bus_call_method(bus, SYSTEMD, SYSTEMD_PATH, SYSTEMD ".Manager", "StartUnit", &err, NULL, "ss", SERVICE, "replace") < 0)
		fprintf(stderr, "cyd-sys-monitor-tray: can't start the service: %s\n", err.message);
	sd_bus_error_free(&err);
	sd_bus_flush_close_unref(bus);
}

static int on_stopped(sd_bus_message *m, void *data, sd_bus_error *err)
{
	const sd_bus_error *e = sd_bus_message_get_error(m);

	(void)data;
	(void)err;
	if (e)
		fprintf(stderr, "cyd-sys-monitor-tray: can't stop the service: %s\n", e->message);
	if (sd_bus_error_has_name(e, SD_BUS_ERROR_ACCESS_DENIED) ||
		sd_bus_error_has_name(e, SD_BUS_ERROR_INTERACTIVE_AUTHORIZATION_REQUIRED)) {
		s_leaving = false;
		return 0;
	}
	return sd_event_exit(s_event, 0);
}

static void leave(void)
{
	sd_bus_message *m = NULL;
	int r;

	if (s_leaving)
		return;
	s_leaving = true;
	s_system = sd_bus_flush_close_unref(s_system);
	if ((r = sd_bus_open_system(&s_system)) < 0 ||
		(r = sd_bus_attach_event(s_system, s_event, 0)) < 0 ||
		(r = sd_bus_message_new_method_call(s_system, &m, SYSTEMD, SYSTEMD_PATH, SYSTEMD ".Manager", "StopUnit")) < 0 ||
		(r = sd_bus_message_append(m, "ss", SERVICE, "replace")) < 0 ||
		(r = sd_bus_message_set_allow_interactive_authorization(m, true)) < 0 ||
		(r = sd_bus_call_async(s_system, NULL, m, on_stopped, NULL, UINT64_MAX)) < 0) {
		fprintf(stderr, "cyd-sys-monitor-tray: can't stop the service: %s\n", strerror(-r));
		sd_event_exit(s_event, 0);
	}
	sd_bus_message_unref(m);
}

static int on_word(sd_event_source *src, int fd, uint32_t events, void *data)
{
	char word[64];
	ssize_t n = recv(fd, word, sizeof(word) - 1, 0);
	char over[16] = "";
	int page = 0;
	int light = 0;
	int turn = 0;

	(void)src;
	(void)events;
	(void)data;
	if (n < 0 && errno == EAGAIN)
		return 0;
	if (n > 0) {
		word[n] = 0;
		sscanf(word, "V,%*[^,],%d,%d,%d,%15s", &page, &light, &turn, over);
		show(true, page, light, turn, !strcmp(over, "bluetooth"));
		return 0;
	}
	s_line = sd_event_source_unref(s_line);
	close(s_door);
	s_door = -1;
	show(false, s_page, s_light, s_turn, s_radio);
	sd_event_source_set_time_relative(s_retry, RETRY_US);
	return sd_event_source_set_enabled(s_retry, SD_EVENT_ONESHOT);
}

static int on_retry(sd_event_source *src, uint64_t when, void *data)
{
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	socklen_t n = offsetof(struct sockaddr_un, sun_path) + sizeof(DOOR);

	(void)when;
	(void)data;
	memcpy(a.sun_path + 1, DOOR, sizeof(DOOR) - 1);
	s_door = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (s_door >= 0 && !connect(s_door, (struct sockaddr *)&a, n) &&
		sd_event_add_io(s_event, &s_line, s_door, EPOLLIN, on_word, NULL) >= 0)
		return 0;
	if (s_door >= 0)
		close(s_door);
	s_door = -1;
	sd_event_source_set_time_relative(src, RETRY_US);
	return sd_event_source_set_enabled(src, SD_EVENT_ONESHOT);
}

static int get_item(sd_bus *bus, const char *path, const char *face, const char *name, sd_bus_message *reply, void *data, sd_bus_error *err)
{
	const char *icon = !s_here ? "cyd-sys-monitor-off" : s_light ? "cyd-sys-monitor-light" : "cyd-sys-monitor-dark";
	char tip[48] = "The display isn't connected";

	(void)bus;
	(void)path;
	(void)face;
	(void)data;
	(void)err;
	if (s_here)
		snprintf(tip, sizeof(tip), "%s mode, over %s", s_light ? "Light" : "Dark", s_radio ? "Bluetooth" : "USB");
	if (!strcmp(name, "ToolTip"))
		return sd_bus_message_append(reply, "(sa(iiay)ss)", "", 0, "CYD Sys Monitor", tip);
	if (!strcmp(name, "ItemIsMenu"))
		return sd_bus_message_append(reply, "b", true);
	if (!strcmp(name, "Menu"))
		return sd_bus_message_append(reply, "o", MENU_PATH);
	return sd_bus_message_append(reply, "s", !strcmp(name, "Category") ? "Hardware" : !strcmp(name, "Id") ? "cyd-sys-monitor" :
		!strcmp(name, "Title") ? "CYD Sys Monitor" : !strcmp(name, "Status") ? "Active" : icon);
}

static int on_ignored(sd_bus_message *m, void *data, sd_bus_error *err)
{
	(void)data;
	(void)err;
	return sd_bus_reply_method_return(m, NULL);
}

static void put_props(sd_bus_message *m, int id)
{
	sd_bus_message_open_container(m, 'a', "{sv}");
	if (id == ROOT) {
		sd_bus_message_append(m, "{sv}", "children-display", "s", "submenu");
	} else if (!s_entry[id].label) {
		sd_bus_message_append(m, "{sv}", "type", "s", "separator");
	} else {
		sd_bus_message_append(m, "{sv}", "label", "s", s_entry[id].label);
		sd_bus_message_append(m, "{sv}", "enabled", "b", s_here || id >= ABOUT);
		if (id < ABOUT) {
			sd_bus_message_append(m, "{sv}", "toggle-type", "s", "radio");
			sd_bus_message_append(m, "{sv}", "toggle-state", "i", s_here && (id == PAGES + s_page || id == DARK + !!s_light || id == TURNS + s_turn / 90));
		}
	}
	sd_bus_message_close_container(m);
}

static void put_entry(sd_bus_message *m, int id, int depth)
{
	sd_bus_message_open_container(m, 'r', "ia{sv}av");
	sd_bus_message_append(m, "i", id);
	put_props(m, id);
	sd_bus_message_open_container(m, 'a', "v");
	for (int i = ROOT + 1; id == ROOT && depth && i < ENTRIES; i++) {
		sd_bus_message_open_container(m, 'v', "(ia{sv}av)");
		put_entry(m, i, depth - 1);
		sd_bus_message_close_container(m);
	}
	sd_bus_message_close_container(m);
	sd_bus_message_close_container(m);
}

static int finish(sd_bus_message *reply)
{
	int r = sd_bus_send(NULL, reply, NULL);

	sd_bus_message_unref(reply);
	return r;
}

static int on_get_layout(sd_bus_message *m, void *data, sd_bus_error *err)
{
	sd_bus_message *reply;
	int id;
	int depth;
	int r = sd_bus_message_read(m, "ii", &id, &depth);

	(void)data;
	if (r >= 0 && (id < ROOT || id >= ENTRIES))
		return sd_bus_error_set(err, SD_BUS_ERROR_INVALID_ARGS, "no such menu entry");
	if (r < 0 || (r = sd_bus_message_new_method_return(m, &reply)) < 0)
		return r;
	sd_bus_message_append(reply, "u", s_revision);
	put_entry(reply, id, depth);
	return finish(reply);
}

static int on_get_props(sd_bus_message *m, void *data, sd_bus_error *err)
{
	sd_bus_message *reply;
	const int32_t *want;
	size_t bytes;
	int r = sd_bus_message_read_array(m, 'i', (const void **)&want, &bytes);

	(void)data;
	(void)err;
	if (r < 0 || (r = sd_bus_message_new_method_return(m, &reply)) < 0)
		return r;
	sd_bus_message_open_container(reply, 'a', "(ia{sv})");
	for (int id = ROOT; id < ENTRIES; id++) {
		bool wanted = !bytes;
		for (size_t i = 0; i < bytes / sizeof(*want); i++)
			wanted |= want[i] == id;
		if (!wanted)
			continue;
		sd_bus_message_open_container(reply, 'r', "ia{sv}");
		sd_bus_message_append(reply, "i", id);
		put_props(reply, id);
		sd_bus_message_close_container(reply);
	}
	sd_bus_message_close_container(reply);
	return finish(reply);
}

static int read_event(sd_bus_message *m)
{
	const char *what;
	int id;
	int r = sd_bus_message_read(m, "is", &id, &what);

	if (r > 0 && !strcmp(what, "clicked")) {
		if (id == EXIT)
			leave();
		else if (id == ABOUT)
			open_about();
		else
			ask(id);
	}
	return r < 0 ? r : sd_bus_message_skip(m, "vu");
}

static int on_event(sd_bus_message *m, void *data, sd_bus_error *err)
{
	int r = read_event(m);

	(void)data;
	(void)err;
	return r < 0 ? r : sd_bus_reply_method_return(m, NULL);
}

static int on_events(sd_bus_message *m, void *data, sd_bus_error *err)
{
	int r = sd_bus_message_enter_container(m, 'a', "(isvu)");

	(void)data;
	(void)err;
	while (r >= 0 && (r = sd_bus_message_enter_container(m, 'r', "isvu")) > 0) {
		r = read_event(m);
		if (r >= 0)
			r = sd_bus_message_exit_container(m);
	}
	return r < 0 ? r : sd_bus_reply_method_return(m, "ai", 0);
}

static int on_about_to_show(sd_bus_message *m, void *data, sd_bus_error *err)
{
	(void)data;
	(void)err;
	return sd_bus_reply_method_return(m, "b", false);
}

static int on_about_to_show_group(sd_bus_message *m, void *data, sd_bus_error *err)
{
	(void)data;
	(void)err;
	return sd_bus_reply_method_return(m, "aiai", 0, 0);
}

static int get_menu(sd_bus *bus, const char *path, const char *face, const char *name, sd_bus_message *reply, void *data, sd_bus_error *err)
{
	(void)bus;
	(void)path;
	(void)face;
	(void)data;
	(void)err;
	if (!strcmp(name, "Version"))
		return sd_bus_message_append(reply, "u", 3);
	if (!strcmp(name, "IconThemePath"))
		return sd_bus_message_append(reply, "as", 0);
	return sd_bus_message_append(reply, "s", !strcmp(name, "Status") ? "normal" : "ltr");
}

static const sd_bus_vtable s_item[] = {
	SD_BUS_VTABLE_START(SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_PROPERTY("Category", "s", get_item, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("Id", "s", get_item, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("Title", "s", get_item, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("Status", "s", get_item, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("IconName", "s", get_item, 0, 0),
	SD_BUS_PROPERTY("ToolTip", "(sa(iiay)ss)", get_item, 0, 0),
	SD_BUS_PROPERTY("ItemIsMenu", "b", get_item, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("Menu", "o", get_item, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_METHOD("ContextMenu", "ii", "", on_ignored, 0),
	SD_BUS_METHOD("Scroll", "is", "", on_ignored, 0),
	SD_BUS_SIGNAL("NewIcon", "", 0),
	SD_BUS_SIGNAL("NewToolTip", "", 0),
	SD_BUS_VTABLE_END,
};

static const sd_bus_vtable s_menu[] = {
	SD_BUS_VTABLE_START(SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_PROPERTY("Version", "u", get_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("TextDirection", "s", get_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("Status", "s", get_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("IconThemePath", "as", get_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_METHOD("GetLayout", "iias", "u(ia{sv}av)", on_get_layout, 0),
	SD_BUS_METHOD("GetGroupProperties", "aias", "a(ia{sv})", on_get_props, 0),
	SD_BUS_METHOD("Event", "isvu", "", on_event, 0),
	SD_BUS_METHOD("EventGroup", "a(isvu)", "ai", on_events, 0),
	SD_BUS_METHOD("AboutToShow", "i", "b", on_about_to_show, 0),
	SD_BUS_METHOD("AboutToShowGroup", "ai", "aiai", on_about_to_show_group, 0),
	SD_BUS_SIGNAL("LayoutUpdated", "ui", 0),
	SD_BUS_VTABLE_END,
};

static int on_enlisted(sd_bus_message *m, void *data, sd_bus_error *err)
{
	(void)data;
	(void)err;
	if (sd_bus_message_is_method_error(m, NULL))
		fprintf(stderr, "cyd-sys-monitor-tray: no system tray yet, waiting for one\n");
	return 0;
}

static int enlist(void)
{
	return sd_bus_call_method_async(s_bus, NULL, WATCHER, "/StatusNotifierWatcher", WATCHER, "RegisterStatusNotifierItem",
		on_enlisted, NULL, "s", ITEM_PATH);
}

static int on_owner(sd_bus_message *m, void *data, sd_bus_error *err)
{
	const char *owner;
	int r = sd_bus_message_read(m, "sss", NULL, NULL, &owner);

	(void)data;
	(void)err;
	return r < 0 || !*owner ? r : enlist();
}

static int start(void)
{
	sigset_t stop;
	int r;

	sigemptyset(&stop);
	sigaddset(&stop, SIGTERM);
	sigaddset(&stop, SIGINT);
	sigaddset(&stop, SIGCHLD);
	sigprocmask(SIG_BLOCK, &stop, NULL);
	if ((r = sd_event_default(&s_event)) < 0 ||
		(r = sd_event_add_signal(s_event, NULL, SIGTERM, NULL, NULL)) < 0 ||
		(r = sd_event_add_signal(s_event, NULL, SIGINT, NULL, NULL)) < 0 ||
		(r = sd_event_add_time_relative(s_event, &s_retry, CLOCK_MONOTONIC, 0, 0, on_retry, NULL)) < 0 ||
		(r = sd_bus_open_user(&s_bus)) < 0 ||
		(r = sd_bus_set_exit_on_disconnect(s_bus, true)) < 0 ||
		(r = sd_bus_attach_event(s_bus, s_event, 0)) < 0 ||
		(r = sd_bus_request_name(s_bus, ONLY_ONE, 0)) < 0 ||
		(r = sd_bus_add_object_vtable(s_bus, NULL, ITEM_PATH, ITEM, s_item, NULL)) < 0 ||
		(r = sd_bus_add_object_vtable(s_bus, NULL, MENU_PATH, MENU, s_menu, NULL)) < 0 ||
		(r = sd_bus_add_match(s_bus, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" WATCHER "'",
			on_owner, NULL)) < 0)
		return r;
	return enlist();
}

int main(int argc, char **argv)
{
	int r;

	if (argc > 1) {
		bool version = !strcmp(argv[1], "--version");
		fprintf(version ? stdout : stderr, version ? "cyd-sys-monitor-tray %s\n" : "usage: cyd-sys-monitor-tray [--version]\n", VERSION);
		return !version;
	}
	start_service();
	r = start();
	if (r == -EEXIST) {
		fprintf(stderr, "cyd-sys-monitor-tray: already running\n");
		return 0;
	}
	if (r >= 0)
		r = sd_event_loop(s_event);
	else
		fprintf(stderr, "cyd-sys-monitor-tray: %s\n", strerror(-r));
	sd_bus_flush_close_unref(s_system);
	sd_bus_flush_close_unref(s_bus);
	return r < 0;
}
