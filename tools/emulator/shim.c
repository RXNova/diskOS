/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Preloaded under mq_ui by the emulator: the Disc's screen, touch panel and /sys files, so the UI itself needs no
 * change. The framebuffer is a file shared with server.py; the touch panel is a socket server.py writes evdev
 * events to, and so are the side buttons; /sys/class and /proc/mounts read from /run/emu. */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <net/if.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define EMU "/run/emu"
#define SIZE 360
#define NEXT(name) ({ static __typeof__(&name) next; if(!next) next = (__typeof__(&name))dlsym(RTLD_NEXT, #name); next; })

static const char *map(const char *path, char *buf, size_t n){
    if(!path) return path;
    if(!strcmp(path, "/dev/fb0")) return EMU "/fb";
    if(!strcmp(path, "/proc/mounts")) return EMU "/mounts";
    if(strncmp(path, "/sys/class/", 11)) return path;
    return snprintf(buf, n, EMU "%s", path) < (int)n ? buf : path;
}
#define MAP(path) char mapped[512]; path = map(path, mapped, sizeof mapped)

static int input_open(const char *name, int flags){
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, EMU "/%s.sock", name);
    int fd = socket(AF_UNIX, SOCK_STREAM | (flags & O_CLOEXEC ? SOCK_CLOEXEC : 0) |
                             (flags & O_NONBLOCK ? SOCK_NONBLOCK : 0), 0);
    if(fd >= 0 && connect(fd, (struct sockaddr *)&a, sizeof a)){ close(fd); fd = -1; errno = ENODEV; }
    return fd;
}
static int open_mapped(int dir, const char *path, int flags, mode_t mode){
    if(path && !strcmp(path, "/dev/input/event1")) return input_open("touch", flags);
    if(path && !strcmp(path, "/dev/input/event0")){          /* the UI watches the buttons, and can press one for the player */
        if((flags & O_ACCMODE) == O_RDONLY) return input_open("buttons", flags);
        path = EMU "/keys";
    }
    MAP(path);
    return NEXT(openat)(dir, path, flags, mode);
}
#define MODE(flags) mode_t mode = 0; if((flags) & (O_CREAT | O_TMPFILE)){ va_list ap; va_start(ap, flags); mode = va_arg(ap, mode_t); va_end(ap); }
int open(const char *path, int flags, ...){ MODE(flags) return open_mapped(AT_FDCWD, path, flags, mode); }
int open64(const char *path, int flags, ...){ MODE(flags) return open_mapped(AT_FDCWD, path, flags, mode); }
int openat(int dir, const char *path, int flags, ...){ MODE(flags) return open_mapped(dir, path, flags, mode); }
FILE *fopen(const char *path, const char *how){ MAP(path); return NEXT(fopen)(path, how); }
FILE *fopen64(const char *path, const char *how){ MAP(path); return NEXT(fopen64)(path, how); }
int access(const char *path, int how){ MAP(path); return NEXT(access)(path, how); }
int stat(const char *path, struct stat *st){ MAP(path); return NEXT(stat)(path, st); }
DIR *opendir(const char *path){ MAP(path); return NEXT(opendir)(path); }

int ioctl(int fd, unsigned long request, ...){
    va_list ap; va_start(ap, request); void *arg = va_arg(ap, void *); va_end(ap);
    switch(request){
    case FBIOGET_VSCREENINFO: {
        struct fb_var_screeninfo *v = arg;
        memset(v, 0, sizeof *v);
        v->xres = v->yres = v->xres_virtual = v->yres_virtual = SIZE; v->bits_per_pixel = 32;
        return 0; }
    case FBIOGET_FSCREENINFO: {
        struct fb_fix_screeninfo *f = arg;
        memset(f, 0, sizeof *f);
        f->line_length = SIZE * 4; f->smem_len = SIZE * SIZE * 4;
        return 0; }
    case FBIOPAN_DISPLAY: case FBIOBLANK: return 0;
    case EVIOCGABS(ABS_X): case EVIOCGABS(ABS_Y): {
        struct input_absinfo *a = arg;
        memset(a, 0, sizeof *a); a->maximum = SIZE - 1;
        return 0; }
    case SIOCGIFADDR: {                                      /* the Disc's Wi-Fi is the container's network */
        struct ifreq *r = arg;
        if(strcmp(r->ifr_name, "wlan0")) return NEXT(ioctl)(fd, request, arg);
        strcpy(r->ifr_name, "eth0");
        int result = NEXT(ioctl)(fd, request, arg);
        strcpy(r->ifr_name, "wlan0");
        return result; }
    default: return NEXT(ioctl)(fd, request, arg);
    }
}
