/*
 * XenonWeb: the first program the kernel runs (built into kernel.elf as its initramfs).
 *
 * It finds the USB stick that holds xenonweb/system.img (FAT32 or exFAT, the same stick XeLL booted
 * from), mounts that image (squashfs, read-only) as the root, moves the stick under it at /mnt/usb
 * (/data in the system: OrbisWeb's /data/Wisp is the stick's Wisp folder) and starts the system's init.
 * Until it finds the stick it says so on the screen and keeps looking.
 *
 * Kernel command line (kboot.conf): xenonweb.root=<path of the image on the stick>
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/loop.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define STICK "/stick"
#define NEWROOT "/newroot"

static char image_path[256] = "/xenonweb/system.img";

static void say(const char *format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    int fd = open("/dev/console", O_WRONLY | O_NOCTTY);
    if (fd < 0)
        fd = 2;
    dprintf(fd, "XenonWeb: %s\n", line);
    if (fd != 2)
        close(fd);
}

static void read_cmdline(void)
{
    char buf[2048] = "";
    int fd = open("/proc/cmdline", O_RDONLY);
    if (fd < 0)
        return;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return;
    buf[n] = 0;
    for (char *word = strtok(buf, " \n"); word; word = strtok(NULL, " \n")) {
        if (!strncmp(word, "xenonweb.root=", 14))
            snprintf(image_path, sizeof image_path, "%s", word + 14);
    }
}

/* Mounts one block device at STICK if it holds the image; 1 when it does */
static int try_device(const char *name)
{
    char dev[64], image[320];
    snprintf(dev, sizeof dev, "/dev/%s", name);
    static const char *const types[] = { "vfat", "exfat", "ext4", NULL };
    for (int t = 0; types[t]; t++) {
        const char *options = !strcmp(types[t], "vfat") ? "utf8,shortname=mixed,flush,errors=remount-ro"
            : !strcmp(types[t], "exfat") ? "iocharset=utf8" : "";
        if (mount(dev, STICK, types[t], MS_NOATIME, options) != 0)
            continue;
        snprintf(image, sizeof image, STICK "%s", image_path);
        if (access(image, R_OK) == 0) {
            say("found %s on %s (%s)", image_path, dev, types[t]);
            return 1;
        }
        umount(STICK);
    }
    return 0;
}

static int find_stick(void)
{
    DIR *dir = opendir("/sys/class/block");
    if (!dir)
        return 0;
    int found = 0;
    struct dirent *entry;
    /* partitions first (sda1), then whole disks formatted without a partition table (sda) */
    for (int pass = 0; pass < 2 && !found; pass++) {
        rewinddir(dir);
        while (!found && (entry = readdir(dir))) {
            const char *n = entry->d_name;
            if (strncmp(n, "sd", 2))
                continue;
            const int is_partition = n[strlen(n) - 1] >= '0' && n[strlen(n) - 1] <= '9';
            if (is_partition != (pass == 0))
                continue;
            found = try_device(n);
        }
    }
    closedir(dir);
    return found;
}

/* The image on a loop device, read-only; its device path in out */
static int attach_loop(const char *image, char *out, size_t size)
{
    int control = open("/dev/loop-control", O_RDWR | O_CLOEXEC);
    if (control < 0)
        return -1;
    int number = ioctl(control, LOOP_CTL_GET_FREE);
    close(control);
    if (number < 0)
        return -1;
    snprintf(out, size, "/dev/loop%d", number);
    int loop = open(out, O_RDWR | O_CLOEXEC);
    int file = open(image, O_RDONLY | O_CLOEXEC);
    if (loop < 0 || file < 0)
        return -1;
    struct loop_config config;
    memset(&config, 0, sizeof config);
    config.fd = (unsigned) file;
    config.info.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR;
    int r = ioctl(loop, LOOP_CONFIGURE, &config);
    if (r < 0) {
        /* (older kernels: two steps) */
        r = ioctl(loop, LOOP_SET_FD, file);
        if (r == 0) {
            struct loop_info64 info;
            memset(&info, 0, sizeof info);
            info.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR;
            r = ioctl(loop, LOOP_SET_STATUS64, &info);
        }
    }
    close(file);
    close(loop);
    return r;
}

static void move_to(const char *from, const char *to)
{
    mkdir(to, 0755);
    if (mount(from, to, NULL, MS_MOVE, NULL) != 0)
        say("could not move %s to %s (%s)", from, to, strerror(errno));
}

int main(void)
{
    mkdir("/proc", 0755);
    mkdir("/sys", 0755);
    mkdir("/dev", 0755);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mkdir(STICK, 0755);
    mkdir(NEWROOT, 0755);
    read_cmdline();
    say("looking for the USB stick with %s", image_path);

    /* USB storage appears a few seconds after the kernel starts; a stick put in later is found too */
    for (int tries = 0; !find_stick(); tries++) {
        if (tries == 20)
            say("no USB stick with %s yet: put in the stick XenonWeb was copied to", image_path);
        sleep(tries < 20 ? 1 : 3);
    }

    char image[320], loop[32];
    snprintf(image, sizeof image, STICK "%s", image_path);
    if (attach_loop(image, loop, sizeof loop) != 0 || mount(loop, NEWROOT, "squashfs", MS_RDONLY, NULL) != 0) {
        say("%s could not be opened (%s): copy XenonWeb to the stick again", image_path, strerror(errno));
        for (;;)
            pause();
    }

    /* the stick, /dev, /proc and /sys under the new root, then the new root as / */
    move_to(STICK, NEWROOT "/mnt/usb");
    move_to("/dev", NEWROOT "/dev");
    umount("/proc");
    umount("/sys");
    if (chdir(NEWROOT) != 0 || mount(".", "/", NULL, MS_MOVE, NULL) != 0 || chroot(".") != 0 || chdir("/") != 0) {
        say("could not switch to the system (%s)", strerror(errno));
        for (;;)
            pause();
    }
    /* (the initramfs's files stay in RAM: a few hundred KiB, this program) */
    char *const argv[] = { "/sbin/init", NULL };
    execv("/sbin/init", argv);
    say("the system's init did not start (%s)", strerror(errno));
    for (;;)
        pause();
}
