/* Minimal static ELF PID1 for kernel 7 + Arch on /dev/block/sdc7. */
#define SYS_mknodat 33
#define SYS_mount 40
#define SYS_openat 56
#define SYS_write 64
#define SYS_close 57
#define SYS_mkdirat 34
#define SYS_chdir 80
#define SYS_pivot_root 210
#define SYS_execve 221
#define SYS_exit_group 94
#define SYS_pwrite64 68
#define AT_FDCWD -100

volatile long fleur_dummy_data = 0; /* force a writable PT_LOAD segment */

static long sc(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}
static long sc6(long n, long a, long b, long c, long d, long e) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4) : "memory");
    return x0;
}
static void wr(const char *path, const char *msg) {
    long fd = sc(SYS_openat, AT_FDCWD, (long)path, 0x241, 0644);
    if (fd < 0) return;
    long n = 0; while (msg[n] != 0) n = n + 1;
    sc(SYS_write, fd, (long)msg, n, 0);
    sc(SYS_close, fd, 0, 0, 0);
}
static void num(const char *path, const char *pre, long v) {
    char buf[96]; int i = 0;
    while (*pre) buf[i++] = *pre++;
    int neg = v < 0; if (neg) v = -v;
    char tmp[24]; int j = 0;
    if (v == 0) tmp[j++] = '0';
    while (v) { tmp[j++] = '0' + v % 10; v /= 10; }
    if (neg) buf[i++] = '-';
    while (j) buf[i++] = tmp[--j];
    buf[i++] = '\n'; buf[i] = 0;
    wr(path, buf);
}

static void rawmark(const char *msg) {
    long fd = sc(SYS_openat, AT_FDCWD, (long)"/dev/blkuser", 0x1, 0);
    if (fd < 0) return;
    long n = 0; while (msg[n] != 0) n = n + 1;
    sc6(SYS_pwrite64, fd, (long)msg, n, 1048576, 0);
    sc(SYS_close, fd, 0, 0, 0);
}

void _start(void) {
    rawmark("FLEUR7_ELF_ENTRY\n");
    sc(SYS_mkdirat, AT_FDCWD, (long)"/newroot", 0755, 0);
    /* sdc59 = major 259 minor 43, f2fs */
    sc(SYS_mknodat, AT_FDCWD, (long)"/dev/userdata", 0x6000 | 0644, (259 << 8) | 43);
    sc(SYS_mknodat, AT_FDCWD, (long)"/dev/blkuser", 0x6000 | 0644, (259 << 8) | 43);
    rawmark("FLEUR7_ELF_AFTER_MKNOD\n");
    long dm = sc6(SYS_mount, (long)"/dev/userdata", (long)"/data", (long)"f2fs", 0, 0);
    num("/data/kernel-init-ran", "K7 ELF data=", dm);
    /* try the dynamic shell used by stage 2 */
    const char *senv[] = { "PATH=/system/bin:/system/sbin:/sbin:/bin", 0 };
    const char *sargv[] = { "/system/bin/sh", "/gentoo-init.sh", 0 };
    sc(SYS_execve, (long)"/system/bin/sh", (long)sargv, (long)senv, 0);
    wr("/data/kernel-init-ran", "K7 SHELL EXEC FAILED\n");
    /* sdc7 = major 8 minor 39 */
    long m = sc6(SYS_mount, (long)"/dev/block/sdc7", (long)"/newroot", (long)"ext4", 0, 0);
    num("/newroot/kernel-init-ran", "K7 root mount=", m);
    if (m == 0) {
        sc(SYS_chdir, (long)"/newroot", 0, 0, 0);
        sc(SYS_pivot_root, (long)".", (long)".", 0, 0);
        sc(SYS_chdir, (long)"/", 0, 0, 0);
        const char *envp[] = { "PATH=/bin:/sbin:/usr/bin:/usr/sbin", 0 };
        const char *argv[] = { "/usr/lib/systemd/systemd", 0 };
        sc(SYS_execve, (long)"/usr/lib/systemd/systemd", (long)argv, (long)envp, 0);
        wr("/newroot/kernel-init-ran", "K7 execve FAILED\n");
    }
    sc(SYS_exit_group, 1, 0, 0, 0);
    for (;;) {}
}
