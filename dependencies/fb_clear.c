#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include "fb_clear.h"

bool clear_fb0_all(void) {
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) {
        perror("open /dev/fb0");
        return false;
    }

    struct fb_fix_screeninfo finfo;
    struct fb_var_screeninfo vinfo;
    if (ioctl(fd, FBIOGET_FSCREENINFO, &finfo) < 0) {
        perror("ioctl FBIOGET_FSCREENINFO");
        close(fd);
        return false;
    }
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) < 0) {
        perror("ioctl FBIOGET_VSCREENINFO");
        close(fd);
        return false;
    }

    size_t page_size = (size_t)finfo.line_length * vinfo.yres;
    int pages = vinfo.yres_virtual / vinfo.yres;
    if (pages < 1) pages = 1;

    void* fb = mmap(NULL, finfo.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) {
        perror("mmap framebuffer");
        close(fd);
        return false;
    }

    for (int p = 0; p < pages; ++p) {
        vinfo.yoffset = p * vinfo.yres;
        if (ioctl(fd, FBIOPAN_DISPLAY, &vinfo) < 0) {
            perror("ioctl FBIOPAN_DISPLAY");
        }
        memset((char*)fb + (size_t)p * page_size, 0x00, page_size);
        msync((char*)fb + (size_t)p * page_size, page_size, MS_SYNC);
    }

    vinfo.yoffset = 0;
    ioctl(fd, FBIOPAN_DISPLAY, &vinfo);

    munmap(fb, finfo.smem_len);
    close(fd);
    return true;
}

void force_pan_zero(void)
{
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0)
        return;

    struct fb_var_screeninfo vinfo;
    ioctl(fd, FBIOGET_VSCREENINFO, &vinfo);
    vinfo.yoffset = 0;
    ioctl(fd, FBIOPAN_DISPLAY, &vinfo);

    close(fd);
}