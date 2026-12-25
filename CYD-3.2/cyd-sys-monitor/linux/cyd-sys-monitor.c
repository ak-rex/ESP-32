#define _DEFAULT_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <systemd/sd-bus.h>

#define VERSION "0.3"
#define USB_VENDOR "1a86"
#define USB_CYD "7523"
#define USB_CROWPANEL "7522"
#define MAX_PORTS 32
#define RADIO_CHANNEL 22
#define RFCOMM 3
#define RADIO_SECURITY 4
#define RADIO_BIGGEST_WRITE 12
#define PAIRED_BY_NUMBER 3
#define L2CAP 0
#define PANEL_PORT 0xCD
#define PANEL_UUID "b43ca318-742c-480c-b93b-5cc80152883b"
#define PUBLIC_ADDRESS 1
#define RANDOM_ADDRESS 2
#define PANEL_ANSWER_MS 3000
#define BLUEZ "org.bluez"
#define BLUEZ_ANSWER_US 2000000
#define OBJECTS "org.freedesktop.DBus.ObjectManager"
#define APP_PATH "/com/ak_rex/CydSysMonitor"
#define MAX_ADAPTERS 4
#define MAX_PANELS 8
#define DOOR "cyd-sys-monitor"
#define MAX_TRAYS 8
#define TICK_MS 1000
#define GREETINGS 10
#define FIRST_PROCS_MS 300
#define MAX_CPUS 32
#define PROCS 10
#define MAX_PROCS 20
#define MAX_DISKS 5
#define KERNEL_THREAD 0x00200000
#define KERNEL_SHOWN_AT 1.0f

enum {
	TAB_ALL = -1,
	TAB_RESOURCES,
	TAB_PROCESSES,
	TAB_FILES,
};

enum {
	WISH_MODE,
	WISH_TURN,
	WISH_PAGE,
	WISH_ABOUT,
	WISHES,
};

typedef struct {
	uint64_t total;
	uint64_t idle;
} cpu_t;

typedef struct {
	int64_t when;
	uint64_t in;
	uint64_t out;
} flow_t;

typedef struct {
	int pid;
	bool kernel;
	uint64_t ticks;
	float cpu;
	char name[16];
} task_t;

typedef struct {
	dev_t node;
	struct timespec made;
} other_t;

typedef struct {
	sa_family_t family;
	uint8_t address[6];
	uint8_t channel;
} radio_address_t;

typedef struct {
	uint8_t level;
	uint8_t key_size;
} radio_security_t;

typedef struct {
	sa_family_t family;
	uint16_t port;
	uint8_t address[6];
	uint16_t channel;
	uint8_t kind;
} panel_address_t;

typedef struct {
	const char *path;
	const char *adapter;
	const char *address;
	const char *kind;
	bool takes_apps;
	bool panel;
	int paired;
	int connected;
} thing_t;

static volatile sig_atomic_t s_stop;
static other_t s_other[MAX_PORTS];
static int s_nother;
static bool s_told[MAX_PORTS];
static char s_out[8192];
static size_t s_len;
static char s_in[128];
static size_t s_in_len;
static bool s_found;
static int s_link = -1;
static int s_ear = -1;
static sd_bus *s_bus;
static bool s_look;
static bool s_radio;
static int s_tab;
static bool s_tab_changed;
static int s_rows = PROCS;
static char s_state[48];
static const char *s_wish[WISHES];
static int s_door = -1;
static int s_tray[MAX_TRAYS];
static int s_ncpu = 1;
static cpu_t s_cpu[MAX_CPUS];
static flow_t s_net;
static flow_t s_disk;
static task_t *s_task;
static int s_ntask;
static int64_t s_task_when;

static void on_stop(int sig)
{
	(void)sig;
	s_stop = 1;
}

static int64_t now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void put(const char *fmt, ...)
{
	char body[600];
	uint8_t sum = 0;
	va_list ap;

	va_start(ap, fmt);
	int n = vsnprintf(body, sizeof(body), fmt, ap);
	va_end(ap);
	if (n < 0 || n >= (int)sizeof(body) || s_len + n + 6 > sizeof(s_out))
		return;
	for (int i = 0; i < n; i++)
		sum ^= (uint8_t)body[i];
	s_len += sprintf(s_out + s_len, "$%s*%02X\n", body, sum);
}

static size_t biggest_write(int fd)
{
	uint16_t bytes;
	socklen_t n = sizeof(bytes);

	return getsockopt(fd, SOL_BLUETOOTH, RADIO_BIGGEST_WRITE, &bytes, &n) || !bytes ? sizeof(s_out) : bytes;
}

static bool flush(int fd)
{
	size_t max = biggest_write(fd);
	size_t done = 0;

	while (done < s_len) {
		ssize_t n = write(fd, s_out + done, s_len - done < max ? s_len - done : max);
		if (n > 0) {
			done += n;
			continue;
		}
		if (n < 0 && errno == EINTR && !s_stop)
			continue;
		if (n < 0 && errno != EAGAIN)
			break;
		struct pollfd p = {.fd = fd, .events = POLLOUT};
		if (poll(&p, 1, 2000) <= 0 || p.revents & (POLLERR | POLLHUP | POLLNVAL))
			break;
	}
	bool ok = done == s_len;
	s_len = 0;
	return ok;
}

static void clean(char *s)
{
	for (; *s; s++)
		if (!isprint((unsigned char)*s) || strchr(",*$", *s))
			*s = *s == ',' ? ' ' : '?';
}

static void put_cpu(void)
{
	FILE *f = fopen("/proc/stat", "r");
	char line[1024];
	char body[256] = "C";
	int len = 1;
	int n = 0;

	if (!f)
		return;
	while (fgets(line, sizeof(line), f) && !strncmp(line, "cpu", 3)) {
		unsigned long long v[8] = {0};
		uint64_t total = 0;
		if (!isdigit((unsigned char)line[3]) || n >= MAX_CPUS)
			continue;
		if (sscanf(line, "%*s %llu %llu %llu %llu %llu %llu %llu %llu",
			&v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) < 4)
			continue;
		for (int i = 0; i < 8; i++)
			total += v[i];
		uint64_t idle = v[3] + v[4];
		uint64_t dt = total - s_cpu[n].total;
		uint64_t di = idle > s_cpu[n].idle ? idle - s_cpu[n].idle : 0;
		int load = dt > 0 && di <= dt ? (int)((dt - di) * 1000 / dt) : 0;
		s_cpu[n].total = total;
		s_cpu[n].idle = idle;
		len += snprintf(body + len, sizeof(body) - len, ",%d", load);
		n++;
	}
	fclose(f);
	if (n)
		s_ncpu = n;
	put("%s", body);
}

static void put_memory(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	uint64_t total = 0, avail = 0, buffers = 0, cached = 0, slab = 0, swap = 0, swap_free = 0;
	const struct {
		const char *key;
		uint64_t *value;
	} want[] = {
		{"MemTotal:", &total}, {"MemAvailable:", &avail}, {"Buffers:", &buffers}, {"Cached:", &cached},
		{"SReclaimable:", &slab}, {"SwapTotal:", &swap}, {"SwapFree:", &swap_free},
	};
	char line[256];
	char key[64];
	unsigned long long v;

	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%63s %llu", key, &v) != 2)
			continue;
		for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++)
			if (!strcmp(key, want[i].key))
				*want[i].value = v;
	}
	fclose(f);
	put("M,%llu,%llu,%llu,%llu,%llu", (unsigned long long)(total - avail), (unsigned long long)total,
		(unsigned long long)(buffers + cached + slab), (unsigned long long)(swap - swap_free), (unsigned long long)swap);
}

static void put_flow(char kind, flow_t *last, uint64_t in, uint64_t out)
{
	int64_t t = now_ms();
	int64_t dt = t - last->when;
	uint64_t a = last->when && dt > 0 && in >= last->in ? (in - last->in) * 1000 / dt : 0;
	uint64_t b = last->when && dt > 0 && out >= last->out ? (out - last->out) * 1000 / dt : 0;

	*last = (flow_t){t, in, out};
	put("%c,%llu,%llu,%llu,%llu", kind, (unsigned long long)a, (unsigned long long)b,
		(unsigned long long)in, (unsigned long long)out);
}

static bool real_device(const char *base, const char *name)
{
	char path[256];

	snprintf(path, sizeof(path), "%s/%s/device", base, name);
	return access(path, F_OK) == 0;
}

static void put_network(void)
{
	FILE *f = fopen("/proc/net/dev", "r");
	uint64_t in = 0, out = 0;
	char line[512];

	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		unsigned long long rx, tx;
		char *colon = strchr(line, ':');
		if (!colon)
			continue;
		*colon = 0;
		char *name = line + strspn(line, " ");
		if (sscanf(colon + 1, "%llu %*u %*u %*u %*u %*u %*u %*u %llu", &rx, &tx) != 2)
			continue;
		if (!real_device("/sys/class/net", name))
			continue;
		in += rx;
		out += tx;
	}
	fclose(f);
	put_flow('N', &s_net, in, out);
}

static void put_disk(void)
{
	FILE *f = fopen("/proc/diskstats", "r");
	uint64_t in = 0, out = 0;
	char line[512];

	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		unsigned long long rd, wr;
		char name[64];
		if (sscanf(line, "%*u %*u %63s %*u %*u %llu %*u %*u %*u %llu", name, &rd, &wr) != 3)
			continue;
		if (!real_device("/sys/block", name))
			continue;
		in += rd * 512;
		out += wr * 512;
	}
	fclose(f);
	put_flow('D', &s_disk, in, out);
}

static bool read_text(const char *path, char *out, size_t max)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return false;
	ssize_t n = read(fd, out, max - 1);
	close(fd);
	if (n <= 0)
		return false;
	out[n] = 0;
	return true;
}

static bool read_task(int pid, task_t *t)
{
	char path[64];
	char s[1024];
	unsigned long long user, sys;
	unsigned int flags;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	if (!read_text(path, s, sizeof(s)))
		return false;
	char *a = strchr(s, '(');
	char *b = strrchr(s, ')');
	if (!a || !b || b < a)
		return false;
	*b = 0;
	if (sscanf(b + 1, " %*c %*d %*d %*d %*d %*d %u %*u %*u %*u %*u %llu %llu", &flags, &user, &sys) != 3)
		return false;
	t->pid = pid;
	t->kernel = flags & KERNEL_THREAD;
	t->ticks = user + sys;
	t->cpu = 0;
	snprintf(t->name, sizeof(t->name), "%s", a + 1);
	return true;
}

static int by_pid(const void *a, const void *b)
{
	return ((const task_t *)a)->pid - ((const task_t *)b)->pid;
}

static bool scan_tasks(void)
{
	DIR *d = opendir("/proc");
	int64_t t = now_ms();
	float whole = (t - s_task_when) / 1000.0f * sysconf(_SC_CLK_TCK) * s_ncpu;
	struct dirent *e;
	task_t *list = NULL;
	int n = 0;
	int room = 0;

	if (!d)
		return false;
	while ((e = readdir(d))) {
		if (!isdigit((unsigned char)e->d_name[0]))
			continue;
		if (n == room) {
			room = room ? room * 2 : 512;
			task_t *more = realloc(list, room * sizeof(*list));
			if (!more)
				break;
			list = more;
		}
		if (read_task(atoi(e->d_name), &list[n]))
			n++;
	}
	closedir(d);
	qsort(list, n, sizeof(*list), by_pid);
	for (int i = 0; i < n && s_ntask; i++) {
		const task_t *old = bsearch(&list[i], s_task, s_ntask, sizeof(*s_task), by_pid);
		uint64_t before = old && old->ticks <= list[i].ticks ? old->ticks : 0;
		if (whole > 0)
			list[i].cpu = 100 * (list[i].ticks - before) / whole;
	}
	free(s_task);
	s_task = list;
	s_ntask = n;
	s_task_when = t;
	return true;
}

static void full_name(const task_t *t, char *out, size_t max)
{
	char path[64];
	char s[512];

	snprintf(out, max, "%s", t->name);
	if (strlen(t->name) < sizeof(t->name) - 1)
		return;
	snprintf(path, sizeof(path), "/proc/%d/cmdline", t->pid);
	if (!read_text(path, s, sizeof(s)))
		return;
	char *slash = strrchr(s, '/');
	char *base = slash ? slash + 1 : s;
	base[strcspn(base, " ")] = 0;
	if (!strncmp(base, t->name, strlen(t->name)))
		snprintf(out, max, "%.*s", (int)max - 1, base);
}

static uint64_t own_memory(int pid)
{
	char path[64];
	char s[128];
	unsigned long long all, shared;

	snprintf(path, sizeof(path), "/proc/%d/statm", pid);
	if (!read_text(path, s, sizeof(s)) || sscanf(s, "%*u %llu %llu", &all, &shared) != 2 || shared > all)
		return 0;
	return (all - shared) * (sysconf(_SC_PAGESIZE) / 1024);
}

static void put_processes(void)
{
	const task_t *top[MAX_PROCS];
	int n = 0;

	if (!scan_tasks())
		return;
	for (int i = 0; i < s_ntask; i++) {
		const task_t *t = &s_task[i];
		if (t->kernel && t->cpu < KERNEL_SHOWN_AT)
			continue;
		int k = n < s_rows ? n++ : s_rows;
		while (k > 0 && (t->cpu > top[k - 1]->cpu || (t->cpu == top[k - 1]->cpu && t->ticks > top[k - 1]->ticks))) {
			if (k < s_rows)
				top[k] = top[k - 1];
			k--;
		}
		if (k < s_rows)
			top[k] = t;
	}
	for (int i = 0; i < n; i++) {
		char name[28];
		full_name(top[i], name, sizeof(name));
		clean(name);
		put("P,%d,%d,%d,%d,%llu,%s", i, n, top[i]->pid, (int)(top[i]->cpu * 10 + 0.5f),
			(unsigned long long)own_memory(top[i]->pid), name);
	}
}

static void unescape(char *s)
{
	char *out = s;

	while (*s) {
		if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] && s[3]) {
			*out++ = (s[1] - '0') << 6 | (s[2] - '0') << 3 | (s[3] - '0');
			s += 4;
		} else {
			*out++ = *s++;
		}
	}
	*out = 0;
}

static const char *tail(const char *s, size_t n)
{
	size_t len = strlen(s);

	return len > n ? s + len - n : s;
}

static void put_files(void)
{
	FILE *f = fopen("/proc/self/mounts", "r");
	char dev[MAX_DISKS][128];
	char mount[MAX_DISKS][256];
	char type[MAX_DISKS][32];
	struct statvfs v[MAX_DISKS];
	char line[1024];
	int n = 0;

	if (!f)
		return;
	while (n < MAX_DISKS && fgets(line, sizeof(line), f)) {
		bool seen = false;
		if (sscanf(line, "%127s %255s %31s", dev[n], mount[n], type[n]) != 3)
			continue;
		if (strncmp(dev[n], "/dev/", 5) || !strncmp(dev[n], "/dev/loop", 9))
			continue;
		for (int i = 0; i < n; i++)
			seen |= !strcmp(dev[i], dev[n]);
		unescape(mount[n]);
		if (seen || statvfs(mount[n], &v[n]) || !v[n].f_blocks)
			continue;
		n++;
	}
	fclose(f);
	if (!n)
		put("F,0,0");
	for (int i = 0; i < n; i++) {
		uint64_t unit = v[i].f_frsize;
		clean(dev[i]);
		clean(mount[i]);
		clean(type[i]);
		put("F,%d,%d,%llu,%llu,%llu,%.11s,%.27s,%.35s", i, n,
			(unsigned long long)((v[i].f_blocks - v[i].f_bfree) * unit / 1024),
			(unsigned long long)(v[i].f_bavail * unit / 1024),
			(unsigned long long)(v[i].f_blocks * unit / 1024), type[i], dev[i], tail(mount[i], 35));
	}
}

static void put_sample(void)
{
	put_cpu();
	put_memory();
	put_network();
	put_disk();
	if (s_tab == TAB_PROCESSES || s_tab == TAB_ALL)
		put_processes();
	if (s_tab == TAB_FILES || s_tab == TAB_ALL)
		put_files();
	put("T");
}

static void drop_tray(int i)
{
	if (s_tray[i] >= 0)
		close(s_tray[i]);
	s_tray[i] = -1;
}

static void tell_tray(int i)
{
	char word[sizeof(s_state) + 16];
	int n = snprintf(word, sizeof(word), "%s,%s", s_state, s_radio ? "bluetooth" : "usb");

	if (s_tray[i] >= 0 && send(s_tray[i], word, n, MSG_NOSIGNAL | MSG_DONTWAIT) < 0)
		drop_tray(i);
}

static void hear_tray(int i)
{
	static const struct {
		const char *line;
		int wish;
	} known[] = {
		{"L,0", WISH_MODE}, {"L,1", WISH_MODE},
		{"O,0", WISH_TURN}, {"O,90", WISH_TURN}, {"O,180", WISH_TURN}, {"O,270", WISH_TURN},
		{"G,0", WISH_PAGE}, {"G,1", WISH_PAGE}, {"G,2", WISH_PAGE},
		{"A,0", WISH_ABOUT}, {"A,1", WISH_ABOUT},
	};
	char word[16];
	ssize_t n = recv(s_tray[i], word, sizeof(word) - 1, MSG_DONTWAIT);

	if (n <= 0) {
		drop_tray(i);
		return;
	}
	word[n] = 0;
	for (size_t k = 0; k < sizeof(known) / sizeof(known[0]); k++)
		if (!strcmp(word, known[k].line))
			s_wish[known[k].wish] = known[k].line;
}

static void let_tray_in(void)
{
	int fd = accept(s_door, NULL, NULL);

	for (int i = 0; fd >= 0 && i < MAX_TRAYS; i++) {
		if (s_tray[i] >= 0)
			continue;
		s_tray[i] = fd;
		tell_tray(i);
		return;
	}
	if (fd >= 0)
		close(fd);
}

static void open_door(void)
{
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	socklen_t n = offsetof(struct sockaddr_un, sun_path) + sizeof(DOOR);

	memcpy(a.sun_path + 1, DOOR, sizeof(DOOR) - 1);
	memset(s_wish, 0, sizeof(s_wish));
	s_door = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (s_door >= 0 && !bind(s_door, (struct sockaddr *)&a, n) && !listen(s_door, MAX_TRAYS))
		return;
	fprintf(stderr, "cyd-sys-monitor: can't open the link for the tray icon: %s\n", strerror(errno));
	if (s_door >= 0)
		close(s_door);
	s_door = -1;
}

static void close_door(void)
{
	for (int i = 0; i < MAX_TRAYS; i++)
		drop_tray(i);
	if (s_door >= 0)
		close(s_door);
	s_door = -1;
}

static void read_reply(int fd)
{
	char buf[256];
	ssize_t n = read(fd, buf, sizeof(buf));

	for (ssize_t i = 0; i < n; i++) {
		if (buf[i] != '\n') {
			if (s_in_len < sizeof(s_in) - 1)
				s_in[s_in_len++] = buf[i];
			continue;
		}
		s_in[s_in_len] = 0;
		s_in_len = 0;
		char version[16];
		int tab;
		int rows;
		char *v = strstr(s_in, "$V,");
		char *w = strstr(s_in, "$W,");
		if (w && sscanf(w, "$W,%d", &rows) == 1 && rows > 0)
			s_rows = rows < MAX_PROCS ? rows : MAX_PROCS;
		if (!v || sscanf(v, "$V,%15[^,],%d", version, &tab) != 2)
			continue;
		s_found = true;
		s_tab_changed |= tab != s_tab;
		s_tab = tab;
		snprintf(s_state, sizeof(s_state), "%.*s", (int)strcspn(v + 1, "*"), v + 1);
		for (int j = 0; j < MAX_TRAYS; j++)
			tell_tray(j);
	}
}

static bool in_use(const struct stat *s)
{
	char line[256];
	char want[64];
	FILE *f = fopen("/proc/locks", "re");
	bool found = false;

	snprintf(want, sizeof(want), " %02x:%02x:%lu ", major(s->st_dev), minor(s->st_dev), (unsigned long)s->st_ino);
	while (f && !found && fgets(line, sizeof(line), f))
		found = strstr(line, want);
	if (f)
		fclose(f);
	return found;
}

static int link_open(const char *path, const struct stat *s)
{
	struct termios t;

	if (in_use(s)) {
		errno = EBUSY;
		return -1;
	}
	int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return -1;
	if (flock(fd, LOCK_EX | LOCK_NB) || tcgetattr(fd, &t)) {
		close(fd);
		errno = EBUSY;
		return -1;
	}
	ioctl(fd, TIOCEXCL);
	cfmakeraw(&t);
	cfsetspeed(&t, B115200);
	t.c_cflag |= CLOCAL | CREAD;
	t.c_cflag &= ~(HUPCL | CRTSCTS);
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 0;
	tcsetattr(fd, TCSANOW, &t);
	tcflush(fd, TCIOFLUSH);
	return fd;
}

static bool greet(int fd)
{
	s_found = false;
	s_tab = TAB_RESOURCES;
	s_rows = PROCS;
	s_in_len = 0;
	s_tab_changed = false;
	for (int i = 0; i < GREETINGS && !s_stop && !s_found; i++) {
		struct pollfd p = {.fd = fd, .events = POLLIN};
		int64_t end = now_ms() + 500;
		put("Q");
		if (!flush(fd))
			return false;
		while (!s_stop && !s_found && now_ms() < end) {
			if (poll(&p, 1, 100) < 0)
				continue;
			if (p.revents & (POLLERR | POLLHUP | POLLNVAL))
				return false;
			if (p.revents & POLLIN)
				read_reply(fd);
		}
	}
	return s_found;
}

static void nap(int ms)
{
	if (!s_stop)
		poll(NULL, 0, ms);
}

static bool usb_id_is(const char *port, const char *which, const char *want)
{
	char path[128];
	char id[16];

	snprintf(path, sizeof(path), "/sys/class/tty/%s/device/../../%s", port, which);
	return read_text(path, id, sizeof(id)) && !strncmp(id, want, strlen(want));
}

static bool ruled_out(const struct stat *s)
{
	for (int i = 0; i < MAX_PORTS; i++)
		if (s_other[i].node == s->st_rdev && s_other[i].made.tv_sec == s->st_ctim.tv_sec &&
			s_other[i].made.tv_nsec == s->st_ctim.tv_nsec)
			return true;
	return false;
}

static int try_port(const char *path)
{
	struct stat s;

	if (stat(path, &s) || ruled_out(&s))
		return -1;
	int fd = link_open(path, &s);
	bool *told = &s_told[minor(s.st_rdev) % MAX_PORTS];
	if (fd < 0) {
		if (!*told && errno == EBUSY)
			fprintf(stderr, "cyd-sys-monitor: %s is already in use, probably by the cyd-sys-monitor service. Waiting for it.\n", path);
		else if (!*told)
			fprintf(stderr, "cyd-sys-monitor: can't open %s: %s\n", path, strerror(errno));
		*told = true;
		return -1;
	}
	*told = false;
	if (greet(fd)) {
		fprintf(stderr, "cyd-sys-monitor: display found on %s\n", path);
		return fd;
	}
	if (!s_stop) {
		fprintf(stderr, "cyd-sys-monitor: %s isn't the display, leaving it alone until it's plugged in again\n", path);
		s_other[s_nother] = (other_t){s.st_rdev, s.st_ctim};
		s_nother = (s_nother + 1) % MAX_PORTS;
	}
	s_len = 0;
	close(fd);
	return -1;
}

static int find_usb(void)
{
	for (int i = 0; i < MAX_PORTS && !s_stop; i++) {
		char port[16];
		char path[32];
		snprintf(port, sizeof(port), "ttyUSB%d", i);
		snprintf(path, sizeof(path), "/dev/%s", port);
		if (!usb_id_is(port, "idVendor", USB_VENDOR))
			continue;
		if (!usb_id_is(port, "idProduct", USB_CYD) && !usb_id_is(port, "idProduct", USB_CROWPANEL))
			continue;
		int fd = try_port(path);
		if (fd >= 0)
			return fd;
	}
	return -1;
}

static void close_bus(void)
{
	s_bus = sd_bus_close_unref(s_bus);
}

static void hear_bus(void)
{
	int r = 0;

	while (s_bus && !s_stop && (r = sd_bus_process(s_bus, NULL)) > 0)
		;
	if (r < 0)
		close_bus();
}

static void prefer_usb(void)
{
	int tab = s_tab;

	s_radio = false;
	int fd = find_usb();
	if (fd < 0) {
		s_radio = true;
		s_tab = tab;
		return;
	}
	close(s_link);
	close_bus();
	s_link = fd;
}

static void run(bool two_way)
{
	put_sample();
	s_len = 0;
	int64_t next = now_ms() + TICK_MS;
	int64_t soon = 0;

	while (!s_stop) {
		int64_t t = now_ms();
		if (s_tab_changed) {
			s_tab_changed = false;
			if (s_tab == TAB_PROCESSES) {
				scan_tasks();
				soon = t + FIRST_PROCS_MS;
			} else if (s_tab == TAB_FILES) {
				put_files();
			}
		}
		if (soon && t >= soon) {
			soon = 0;
			put_processes();
		}
		if (t >= next) {
			if (s_radio) {
				prefer_usb();
				hear_bus();
			}
			put_sample();
			next += TICK_MS;
			if (next <= t)
				next = t + TICK_MS;
		}
		for (int i = 0; i < WISHES; i++) {
			if (s_wish[i])
				put("%s", s_wish[i]);
			s_wish[i] = NULL;
		}
		if (s_len && !flush(s_link))
			return;
		int64_t until = soon && soon < next ? soon : next;
		int wait = until > now_ms() ? (int)(until - now_ms()) : 0;
		struct pollfd p[2 + MAX_TRAYS] = {{.fd = two_way ? s_link : -1, .events = POLLIN}, {.fd = s_door, .events = POLLIN}};
		for (int i = 0; i < MAX_TRAYS; i++)
			p[2 + i] = (struct pollfd){.fd = s_tray[i], .events = POLLIN};
		if (poll(p, 2 + MAX_TRAYS, wait) <= 0)
			continue;
		if (p[0].revents & (POLLERR | POLLHUP | POLLNVAL))
			return;
		if (p[0].revents)
			read_reply(s_link);
		for (int i = 0; i < MAX_TRAYS; i++)
			if (p[2 + i].revents && s_tray[i] == p[2 + i].fd)
				hear_tray(i);
		if (p[1].revents)
			let_tray_in();
	}
}

static bool has_bluetooth(void)
{
	DIR *d = opendir("/sys/class/bluetooth");
	struct dirent *e;
	bool found = false;

	while (d && (e = readdir(d)))
		found |= e->d_name[0] != '.';
	if (d)
		closedir(d);
	return found;
}

static void open_ear(void)
{
	static bool told;
	const radio_address_t a = {.family = AF_BLUETOOTH, .channel = RADIO_CHANNEL};
	const radio_security_t want = {.level = PAIRED_BY_NUMBER};

	if (s_ear >= 0 || !has_bluetooth())
		return;
	s_ear = socket(AF_BLUETOOTH, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, RFCOMM);
	if (s_ear >= 0 && !setsockopt(s_ear, SOL_BLUETOOTH, RADIO_SECURITY, &want, sizeof(want)) &&
		!bind(s_ear, (const struct sockaddr *)&a, sizeof(a)) && !listen(s_ear, 1)) {
		told = false;
		return;
	}
	if (!told && errno == EADDRINUSE)
		fprintf(stderr, "cyd-sys-monitor: Bluetooth is already in use, probably by the cyd-sys-monitor service. Waiting for it.\n");
	else if (!told)
		fprintf(stderr, "cyd-sys-monitor: can't use Bluetooth: %s\n", strerror(errno));
	told = true;
	if (s_ear >= 0)
		close(s_ear);
	s_ear = -1;
}

static void close_ear(void)
{
	if (s_ear >= 0)
		close(s_ear);
	s_ear = -1;
}

static int on_change(sd_bus_message *m, void *data, sd_bus_error *err)
{
	(void)m;
	(void)data;
	(void)err;
	s_look = true;
	return 0;
}

static int get_uuids(sd_bus *bus, const char *path, const char *face, const char *name, sd_bus_message *reply, void *data, sd_bus_error *err)
{
	(void)bus;
	(void)path;
	(void)face;
	(void)name;
	(void)data;
	(void)err;
	return sd_bus_message_append(reply, "as", 1, PANEL_UUID);
}

static const sd_bus_vtable s_profile[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_PROPERTY("UUIDs", "as", get_uuids, 0, SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_VTABLE_END,
};

static void open_bus(void)
{
	static bool told;
	int r;

	if (s_bus || !has_bluetooth())
		return;
	s_look = true;
	if ((r = sd_bus_open_system(&s_bus)) >= 0 &&
		(r = sd_bus_add_object_manager(s_bus, NULL, APP_PATH)) >= 0 &&
		(r = sd_bus_add_object_vtable(s_bus, NULL, APP_PATH "/profile", BLUEZ ".GattProfile1", s_profile, NULL)) >= 0 &&
		(r = sd_bus_add_match(s_bus, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" BLUEZ "'",
			on_change, NULL)) >= 0 &&
		(r = sd_bus_add_match(s_bus, NULL, "type='signal',sender='" BLUEZ "',interface='" OBJECTS "'", on_change, NULL)) >= 0 &&
		(r = sd_bus_add_match(s_bus, NULL, "type='signal',sender='" BLUEZ "',member='PropertiesChanged',arg0='" BLUEZ ".Device1'",
			on_change, NULL)) >= 0) {
		told = false;
		return;
	}
	if (!told)
		fprintf(stderr, "cyd-sys-monitor: the system bus doesn't let us in, so a CrowPanel only works by USB: %s\n", strerror(-r));
	told = true;
	close_bus();
}

static bool lists_panel(sd_bus_message *m)
{
	const char *uuid;
	bool found = false;

	sd_bus_message_enter_container(m, 'v', "as");
	sd_bus_message_enter_container(m, 'a', "s");
	while (sd_bus_message_read(m, "s", &uuid) > 0)
		found |= !strcasecmp(uuid, PANEL_UUID);
	sd_bus_message_exit_container(m);
	sd_bus_message_exit_container(m);
	return found;
}

static void read_thing(sd_bus_message *m, thing_t *t)
{
	const char *name;

	sd_bus_message_read(m, "o", &t->path);
	sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
	while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
		if (sd_bus_message_read(m, "s", &name) > 0)
			t->takes_apps |= !strcmp(name, BLUEZ ".GattManager1");
		sd_bus_message_enter_container(m, 'a', "{sv}");
		while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
			if (sd_bus_message_read(m, "s", &name) <= 0)
				return;
			if (!strcmp(name, "Address"))
				sd_bus_message_read(m, "v", "s", &t->address);
			else if (!strcmp(name, "AddressType"))
				sd_bus_message_read(m, "v", "s", &t->kind);
			else if (!strcmp(name, "Adapter"))
				sd_bus_message_read(m, "v", "o", &t->adapter);
			else if (!strcmp(name, "Paired"))
				sd_bus_message_read(m, "v", "b", &t->paired);
			else if (!strcmp(name, "Connected"))
				sd_bus_message_read(m, "v", "b", &t->connected);
			else if (!strcmp(name, "UUIDs"))
				t->panel = lists_panel(m);
			else
				sd_bus_message_skip(m, "v");
			sd_bus_message_exit_container(m);
		}
		sd_bus_message_exit_container(m);
		sd_bus_message_exit_container(m);
	}
	sd_bus_message_exit_container(m);
}

static panel_address_t address_of(const thing_t *t, int port)
{
	panel_address_t a = {.family = AF_BLUETOOTH, .port = htole16(port), .kind = PUBLIC_ADDRESS};
	uint8_t *b = a.address;

	if (t->address)
		sscanf(t->address, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]);
	if (t->kind && !strcmp(t->kind, "random"))
		a.kind = RANDOM_ADDRESS;
	return a;
}

static int call_panel(const thing_t *adapter, const thing_t *panel)
{
	const panel_address_t here = address_of(adapter, 0);
	const panel_address_t there = address_of(panel, PANEL_PORT);
	const radio_security_t want = {.level = PAIRED_BY_NUMBER};
	int fd = socket(AF_BLUETOOTH, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, L2CAP);
	struct pollfd p = {.fd = fd, .events = POLLOUT};
	int err;
	socklen_t n = sizeof(err);

	if (fd < 0)
		return -1;
	if (!setsockopt(fd, SOL_BLUETOOTH, RADIO_SECURITY, &want, sizeof(want)) &&
		!bind(fd, (const struct sockaddr *)&here, sizeof(here)) &&
		(!connect(fd, (const struct sockaddr *)&there, sizeof(there)) || errno == EINPROGRESS) &&
		poll(&p, 1, PANEL_ANSWER_MS) > 0 && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &n) && !err)
		return fd;
	close(fd);
	return -1;
}

static sd_bus_message *ask_bluez(void)
{
	sd_bus_message *m = NULL;
	sd_bus_message *reply = NULL;

	if (sd_bus_message_new_method_call(s_bus, &m, BLUEZ, "/", OBJECTS, "GetManagedObjects") >= 0 &&
		sd_bus_message_set_auto_start(m, false) >= 0)
		sd_bus_call(s_bus, m, BLUEZ_ANSWER_US, NULL, &reply);
	sd_bus_message_unref(m);
	return reply;
}

static void sign_up(const char *adapter)
{
	sd_bus_call_method_async(s_bus, NULL, BLUEZ, adapter, BLUEZ ".GattManager1", "RegisterApplication", NULL, NULL, "oa{sv}", APP_PATH, 0);
}

static void sign_off(const char *adapter)
{
	sd_bus_call_method_async(s_bus, NULL, BLUEZ, adapter, BLUEZ ".GattManager1", "UnregisterApplication", NULL, NULL, "o", APP_PATH);
}

static int find_panel(void)
{
	thing_t adapter[MAX_ADAPTERS];
	thing_t panel[MAX_PANELS];
	int adapters = 0;
	int panels = 0;
	int fd = -1;

	open_bus();
	hear_bus();
	if (!s_bus || !s_look)
		return -1;
	s_look = false;
	sd_bus_message *m = ask_bluez();
	if (!m)
		return -1;
	sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}");
	while (sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
		thing_t t = {0};
		read_thing(m, &t);
		if (t.takes_apps && adapters < MAX_ADAPTERS)
			adapter[adapters++] = t;
		else if (t.adapter && t.panel && t.paired && t.connected && panels < MAX_PANELS)
			panel[panels++] = t;
		sd_bus_message_exit_container(m);
	}
	for (int i = 0; i < adapters; i++)
		sign_up(adapter[i].path);
	for (int i = 0; i < panels; i++)
		for (int j = 0; j < adapters && fd < 0 && !s_stop; j++)
			if (!strcmp(panel[i].adapter, adapter[j].path) && (fd = call_panel(&adapter[j], &panel[i])) >= 0) {
				sign_off(adapter[j].path);
				sign_up(adapter[j].path);
			}
	s_look = panels > 0;
	sd_bus_message_unref(m);
	return fd;
}

static int answer_ear(int ms)
{
	struct pollfd p = {.fd = s_ear, .events = POLLIN};

	if (s_stop || poll(&p, 1, ms) <= 0)
		return -1;
	int fd = accept(s_ear, NULL, NULL);
	if (fd < 0) {
		close_ear();
		nap(ms);
		return -1;
	}
	fcntl(fd, F_SETFD, FD_CLOEXEC);
	fcntl(fd, F_SETFL, O_NONBLOCK);
	return fd;
}

static int take_call(int ms)
{
	open_ear();
	int fd = find_panel();
	if (fd < 0)
		fd = answer_ear(ms);
	if (fd < 0)
		return -1;
	if (greet(fd)) {
		fprintf(stderr, "cyd-sys-monitor: display found over Bluetooth\n");
		return fd;
	}
	s_len = 0;
	close(fd);
	return -1;
}

static void serve(int fd, bool radio)
{
	s_link = fd;
	s_radio = radio;
	close_ear();
	if (!radio)
		close_bus();
	open_door();
	run(true);
	close_door();
	if (!s_stop) {
		fprintf(stderr, "cyd-sys-monitor: display disconnected\n");
	} else if (!s_radio) {
		s_len = 0;
		put("B");
		flush(s_link);
	}
	s_len = 0;
	close(s_link);
}

int main(int argc, char **argv)
{
	const char *arg = argc > 1 ? argv[1] : NULL;
	struct sigaction sa = {.sa_handler = on_stop};

	if (arg && !strcmp(arg, "--version")) {
		printf("cyd-sys-monitor %s\n", VERSION);
		return 0;
	}
	if (argc > 2 || (arg && arg[0] == '-' && arg[1])) {
		fprintf(stderr, "usage: cyd-sys-monitor              find the display by USB or Bluetooth and feed it\n"
			"       cyd-sys-monitor /dev/ttyUSB1 use this port only\n"
			"       cyd-sys-monitor -            print the feed instead of sending it\n"
			"       cyd-sys-monitor --version\n");
		return 1;
	}
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	memset(s_tray, -1, sizeof(s_tray));

	if (arg && !strcmp(arg, "-")) {
		s_tab = TAB_ALL;
		s_rows = MAX_PROCS;
		s_link = STDOUT_FILENO;
		run(false);
		s_stop = 1;
	} else {
		fprintf(stderr, "cyd-sys-monitor: looking for the display\n");
	}
	while (!s_stop) {
		int usb = arg ? try_port(arg) : find_usb();
		int radio = usb < 0 && !arg ? take_call(TICK_MS) : -1;
		if (usb >= 0 || radio >= 0)
			serve(usb >= 0 ? usb : radio, radio >= 0);
		else if (arg)
			nap(TICK_MS);
	}
	free(s_task);
	return 0;
}
