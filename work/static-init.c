#define _GNU_SOURCE
#include <fcntl.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <string.h>
#include <stdio.h>
#include <dirent.h>

static void kmsg(const char *s)
{
    int fd = open("/dev/kmsg", O_WRONLY);
    if (fd < 0) return;
    write(fd, s, strlen(s));
    close(fd);
}

static void diag(const char *path, const char *s)
{
    int f = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (f >= 0) { write(f, s, strlen(s)); close(f); }
}

int main(void)
{
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    kmsg("FLEUR_DIAG3_START\n");

    mkdir("/newroot", 0755);
    int ok = 0;
    for (int i = 0; i < 20 && !ok; i++) {
        if (mount("/dev/block/sdc7", "/newroot", "ext4", 0, "rw") == 0) ok = 1;
        else if (mount("/dev/vda", "/newroot", "ext4", 0, "rw") == 0) ok = 1;
        else sleep(1);
    }
    if (!ok) { kmsg("FLEUR_DIAG3_ROOT_FAIL\n"); while (1) pause(); }
    kmsg("FLEUR_DIAG3_ROOT_OK\n");

    char buf[4096];
    int n = 0;
    int f = open("/sys/class/udc", O_RDONLY | O_DIRECTORY);
    if (f >= 0) {
        DIR *d = fdopendir(f);
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            n += snprintf(buf + n, sizeof(buf) - n, "UDC %s\n", e->d_name);
        }
        closedir(d);
    } else n = snprintf(buf, sizeof(buf), "NO_UDC_DIR\n");
    diag("/newroot/fleur-udc-info", buf);

    /* try configfs gadget setup */
    int r = mount("configfs", "/sys/kernel/config", "configfs", 0, NULL);
    snprintf(buf, sizeof(buf), "configfs_mount=%d\n", r);
    int u = open("/newroot/fleur-udc-info", O_WRONLY | O_APPEND);
    if (u >= 0) { write(u, buf, strlen(buf)); close(u); }

    mkdir("/newroot/dev", 0755);
    mount("/dev", "/newroot/dev", NULL, MS_BIND, NULL);
    mkdir("/newroot/proc", 0755);
    mount("/proc", "/newroot/proc", NULL, MS_BIND, NULL);
    mkdir("/newroot/sys", 0755);
    mount("/sys", "/newroot/sys", NULL, MS_BIND, NULL);
    kmsg("FLEUR_DIAG3_EXEC_SYSTEMD\n");
    sync();
    chdir("/newroot");
    chroot(".");
    chdir("/");
    execl("/usr/lib/systemd/systemd", "systemd", NULL);
    while (1) pause();
    return 1;
}
