#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *devpath = argc > 1 ? argv[1] : "/dev/dri/card2";
    int fd = open(devpath, O_RDWR);
    if (fd < 0) { perror("open"); return 1; }
    drmModeRes *res = drmModeGetResources(fd);
    if (!res) { fprintf(stderr, "getres failed\n"); return 1; }
    drmModeConnector *conn = NULL;
    for (int i = 0; i < res->count_connectors; i++) {
        drmModeConnector *c = drmModeGetConnector(fd, res->connectors[i]);
        printf("conn %u type=%d status=%d modes=%d enc=%u\n", c->connector_id,
               c->connector_type, c->connection, c->count_modes, c->encoder_id);
        if (c->connection == DRM_MODE_CONNECTED && c->count_modes > 0 && !conn)
            conn = c;
        else if (c != conn)
            drmModeFreeConnector(c);
    }
    if (!conn) { fprintf(stderr, "no connected connector\n"); return 1; }
    drmModeModeInfo *mode = &conn->modes[0];
    printf("using mode %ux%u@%u\n", mode->hdisplay, mode->vdisplay, mode->vrefresh);
    drmModeEncoder *enc = drmModeGetEncoder(fd, conn->encoder_id);
    if (!enc) { fprintf(stderr, "no encoder\n"); return 1; }
    uint32_t crtc_id = enc->crtc_id;
    if (!crtc_id) {
        for (int i = 0; i < res->count_crtcs; i++) {
            if (enc->possible_crtcs & (1 << i)) { crtc_id = res->crtcs[i]; break; }
        }
    }
    printf("crtc=%u\n", crtc_id);

    struct drm_mode_create_dumb cargs = {0};
    cargs.width = mode->hdisplay;
    cargs.height = mode->vdisplay;
    cargs.bpp = 32;
    if (drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &cargs) < 0) { perror("create dumb"); return 1; }
    uint32_t fb;
    if (drmModeAddFB(fd, cargs.width, cargs.height, 24, 32, cargs.pitch, cargs.handle, &fb) < 0) {
        perror("addfb"); return 1;
    }
    struct drm_mode_map_dumb margs = {0};
    margs.handle = cargs.handle;
    if (drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &margs) < 0) { perror("map dumb"); return 1; }
    void *map = mmap(NULL, cargs.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, margs.offset);
    if (map != MAP_FAILED) {
        memset(map, 0x00, cargs.size); /* black */
        /* white-ish block center: fill whole screen white (0x00ffffff little-endian XRGB) */
        uint32_t *px = map;
        for (size_t i = 0; i < cargs.size / 4; i++) px[i] = 0x00ffffff;
        munmap(map, cargs.size);
    }
    int ret = drmModeSetCrtc(fd, crtc_id, fb, 0, 0, &conn->connector_id, 1, mode);
    if (ret) { fprintf(stderr, "setcrtc failed: %d\n", ret); return 1; }
    printf("modeset OK\n");
    sleep(10);
    return 0;
}
