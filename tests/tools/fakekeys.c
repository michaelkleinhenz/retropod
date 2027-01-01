/* The buttons, the lid and the power key of a device that is not there, for tests in an emulator.
 * fakekeys FIFO: reads "CODE VALUE" (a key) or "lid 0|1" from it, one per line. GPL-2.0-or-later */
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int make(const char *name, const int *keys, int n, int lid)
{
	struct uinput_setup s = { .id = { .bustype = BUS_HOST } };
	int fd = open("/dev/uinput", O_WRONLY);
	strcpy(s.name, name);
	if (n) ioctl(fd, UI_SET_EVBIT, EV_KEY);
	for (int i = 0; i < n; i++) ioctl(fd, UI_SET_KEYBIT, keys[i]);
	if (lid) { ioctl(fd, UI_SET_EVBIT, EV_SW); ioctl(fd, UI_SET_SWBIT, SW_LID); }
	if (fd < 0 || ioctl(fd, UI_DEV_SETUP, &s) || ioctl(fd, UI_DEV_CREATE)) { perror(name); return -1; }
	return fd;
}
static void send(int fd, int type, int code, int value)
{
	struct input_event e[2] = { { .type = type, .code = code, .value = value }, { .type = EV_SYN } };
	if (write(fd, e, sizeof(e)) < 0) perror("event");
}

int main(int argc, char **argv)
{
	static const int pad[] = { BTN_EAST, BTN_SOUTH, BTN_NORTH, BTN_WEST, BTN_DPAD_UP, BTN_DPAD_DOWN, BTN_DPAD_LEFT, BTN_DPAD_RIGHT,
		BTN_SELECT, BTN_START, BTN_MODE, BTN_TL, BTN_TL2, BTN_TR, BTN_TR2 }, vol[] = { KEY_VOLUMEUP, KEY_VOLUMEDOWN }, pek[] = { KEY_POWER };
	int p = make("gamepad", pad, 15, 0), v = make("volume", vol, 2, 0), l = make("lid", 0, 0, 1), k = make("power key", pek, 1, 0), a, b;
	char s[60];
	if (argc < 2) return 1;
	for (;;) {
		FILE *f = fopen(argv[1], "r");
		while (f && fgets(s, sizeof(s), f)) {
			if (sscanf(s, "lid %d", &a) == 1) send(l, EV_SW, SW_LID, a);
			else if (sscanf(s, "%i %d", &a, &b) == 2) send(a == KEY_POWER ? k : a == KEY_VOLUMEUP || a == KEY_VOLUMEDOWN ? v : p, EV_KEY, a, b);
		}
		if (f) fclose(f);
	}
}
