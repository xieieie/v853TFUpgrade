#include "appUp.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <zlib.h>
#include <sys/reboot.h>
#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <ftw.h>
#include <sys/statvfs.h>
#include <linux/rtc.h>
#include <sys/ioctl.h>
#include "UpgradeUI.h"
#include "fb_clear.h"
#include "upgrade_flag.h"


static pthread_t upgradeThreadId;
static volatile sig_atomic_t g_upgrade_done = 0;


static uint64_t upgrade_total_size = 0;
static uint64_t upgrade_write_size = 0;




/* ---------- CRC ---------- */
static uint32_t file_crc(int fd, off_t off, size_t len)
{
    uint8_t buf[4096];
    uint32_t crc = crc32(0L, Z_NULL, 0);

    while (len) {
        size_t r = pread(fd, buf, sizeof(buf), off);
        if (r <= 0) break;
        crc = crc32(crc, buf, r);
        off += r;
        len -= r;
    }
    return crc;
}

static uint32_t calc_header_crc(const pkg_header_t *h)
{
    uint8_t tmp[sizeof(pkg_header_t)];
    size_t crc_off = offsetof(pkg_header_t, header_crc);

    memcpy(tmp, h, sizeof(tmp));
    memset(tmp + crc_off, 0, sizeof(uint32_t));

    return crc32(0, tmp, sizeof(tmp)) & 0xFFFFFFFF;
}

bool RtcGetTime(TTime *time) {
	int rtc_handle;
	int ret = 0;
	struct rtc_time rtc_tm;

	rtc_handle = open("/dev/rtc0",O_RDONLY);
	if (rtc_handle < 0) 
	{  

    	printf("open /dev/rtc0 fail: %s\n", strerror(errno));

		printf("[get]open /dev/rtc0 fail\n"); 
		return  false;
	}
	memset(&rtc_tm,0,sizeof(rtc_tm));
	ret = ioctl(rtc_handle, RTC_RD_TIME, &rtc_tm); 
	if(ret < 0){
		printf("rtcGetTime fail\n");
		close(rtc_handle);
	  return false;
	}

	close(rtc_handle);

	time->nSecond = rtc_tm.tm_sec;  
	time->nMinute = rtc_tm.tm_min; 
	time->nHour = rtc_tm.tm_hour; 
	time->nDay = rtc_tm.tm_mday;  
	time->nMonth = rtc_tm.tm_mon + 1;  //lil 20201203
	time->nYear = rtc_tm.tm_year + 1900;  
	time->nWeek = rtc_tm.tm_wday; 

	return true;
}


static int spaceCheck(void) {
    const char *path = "/opt/work";
    struct statvfs fs;

    if (statvfs(path, &fs) == -1) {
        perror("statvfs");
        return 1;
    }

    unsigned long total = fs.f_blocks * fs.f_frsize;
    unsigned long free  = fs.f_bfree  * fs.f_frsize;
    unsigned long avail = fs.f_bavail * fs.f_frsize;
    unsigned long used  = total - free;

    DBG_PRINT("路径: %s\n", path);
    DBG_PRINT("总空间: %.2f mb\n", total / 1024.0 / 1024);
    DBG_PRINT("已使用: %.2f mb\n", used  / 1024.0 / 1024);
    DBG_PRINT("剩余空间: %.2f mb\n", avail / 1024.0 / 1024);
    DBG_PRINT("使用率: %.2f%%\n", (double)used / total * 100);

    return 0;
}

static void write_version_file(uint16_t major, uint16_t minor)
{
    FILE *fp = NULL;
    int fd;

    fp = fopen(UPGRADE_INFO_FILE, "w");
    if (!fp) {
        perror("fopen tmp");
        return;
    }

    fprintf(fp, "version_major=%u\n", major);
    fprintf(fp, "version_minor=%u\n", minor);

    TTime time = {0};
    RtcGetTime(&time);
    fprintf(fp, "data=%u.%02u.%02u\n", time.nYear, time.nMonth, time.nDay);

    fflush(fp);
    fd = fileno(fp);
    fsync(fd);

    fclose(fp);

}

static int read_version_file(uint16_t *major, uint16_t *minor, TTime *time)
{
    FILE *fp = NULL;
    int ret = -1;

    if (!major || !minor || !time)
        return -1;

    fp = fopen(UPGRADE_INFO_FILE, "r");
    if (!fp) {
        perror("fopen version file");
        return -1;
    }

    /* 初始化 */

    memset(time, 0, sizeof(TTime));

    char line[128];

    while (fgets(line, sizeof(line), fp)) {
        /* version_major=xxx */
        if (sscanf(line, "version_major=%hu", major) == 1)
            continue;

        /* version_minor=xxx */
        if (sscanf(line, "version_minor=%hu", minor) == 1)
            continue;

        unsigned int y, m, d;

        if (sscanf(line, "data=%u.%u.%u", &y, &m, &d) == 3) {
            time->nYear  = y;
            time->nMonth = m;
            time->nDay   = d;
            continue;
        }
    }

    /* 合法性检查 */
    if (*major == 0xFFFF ||
        *minor == 0xFFFF) {
        goto out;
    }

    ret = 0;

out:
    fclose(fp);
    return ret;
}

static int version_compare( uint16_t new_major, uint16_t new_minor)
{
    uint16_t cur_major = 0, cur_minor = 0;
    TTime time;
    read_version_file(&cur_major, &cur_minor, &time);
    SD_UPGRADE_LOG("cur_major:%d, new_major%d, cur_minor:%d, new_minor:%d\n", cur_major, new_major, cur_minor, new_minor);
    if (new_major != cur_major)
        return 1;

    if (new_major == cur_major && new_minor != cur_minor)
        return 1;
    SD_UPGRADE_LOG("the same as version!!!\n");
    return 0;  
}


int check_upgrade_file_version_security(const char *upgrade_file_path){
    int fd = open(upgrade_file_path, O_RDONLY);
    if (fd < 0) return 0;

    pkg_header_t hdr;
    if (read(fd, &hdr, sizeof(hdr)) != sizeof(hdr)) return 0;
    DBG_PRINT("sizeof(pkg_header_t) = %zu\n", sizeof(pkg_header_t));
    DBG_PRINT("========== PKG HEADER ==========\n");
    DBG_PRINT("magic: %.4s\n", hdr.magic);
    DBG_PRINT("pkg_size: %" PRIu64 "\n", hdr.pkg_size);
    DBG_PRINT("version: %u.%u\n", hdr.version_major, hdr.version_minor);
    DBG_PRINT("app_size: %" PRIu64 "\n", hdr.app_size);
    DBG_PRINT("bt_app_size: %" PRIu64 "\n", hdr.bt_app_size);
    DBG_PRINT("body_size: %" PRIu64 "\n", hdr.body_size);
    DBG_PRINT("res_count: %u\n", hdr.res_count);
    DBG_PRINT("lib_count: %u\n", hdr.lib_count);
    DBG_PRINT("carplaylib_count: %u\n", hdr.carplaylib_count);
    DBG_PRINT("header_crc: 0x%08X\n", hdr.header_crc);
    DBG_PRINT("body_crc:   0x%08X\n", hdr.body_crc);
    DBG_PRINT("app_crc: 0x%08X\n", hdr.app_crc);
    DBG_PRINT("bt_app_crc:   0x%08X\n", hdr.bt_app_crc);
    DBG_PRINT("res_crc: 0x%08X\n", hdr.res_crc);
    DBG_PRINT("lib_crc:   0x%08X\n", hdr.lib_crc);
    DBG_PRINT("carplaylib_crc: 0x%08X\n", hdr.carplaylib_crc);

    if (memcmp(hdr.magic, PKG_MAGIC, 4)){
        SD_UPGRADE_LOG("magic check fail\n");
        return 0;
    }

    uint32_t hdr_crc_calc = calc_header_crc(&hdr);
    SD_UPGRADE_LOG("header_crc calc: 0x%08X , hdr.header_crc: 0x%08X -> %s\n",
    hdr_crc_calc, hdr.header_crc,
    hdr_crc_calc == hdr.header_crc ? "OK" : "FAIL");
    if (hdr_crc_calc != hdr.header_crc){
        SD_UPGRADE_LOG("header crc check fail\n");
        return 0;
    }
        
    uint32_t body_crc_calc = file_crc(fd, PKG_HEADER_SIZE, hdr.body_size);
    SD_UPGRADE_LOG("body_crc calc:   0x%08X -> %s\n",
           body_crc_calc,
           body_crc_calc == hdr.body_crc ? "OK" : "FAIL");

    if (body_crc_calc != hdr.body_crc){
        SD_UPGRADE_LOG("body crc check fail\n");
        return 0;
    }  
    
    if(!version_compare( hdr.version_major, hdr.version_minor)) return 0;

    return 1;
}

bool check_app_upgrade_file(const char *upgrade_file_path){
    struct stat buffer;
    bool exists = (stat(upgrade_file_path, &buffer) == 0);
    return exists;
}

bool check_TF_mount(void){
    FILE *fp = NULL;
    char line[256];
    bool ret = false;
    
    fp = fopen("/proc/mounts", "r");
    if (!fp) {
        return false;
    }
    
    while (fgets(line, sizeof(line), fp)) {
        char device[128], mount_point[128];
        if (sscanf(line, "%127s %127s", device, mount_point) == 2) {
            if (strcmp(mount_point, TF_MOUNT_POINT) == 0) {
                ret = true;
                break;
            }
        }
    }
    fclose(fp);
    return ret;
}


void mkdir_p(const char *path)
{
    char tmp[256];
    char *p;

    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';

    for (p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
                return;
            else
            DBG_PRINT("###mkdir file:%s\n", tmp);
            *p = '/';
        }
    }

    if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
        return;
    else
        DBG_PRINT("###end mkdir file:%s\n", tmp);
}

char *get_parent_path(const char *path)
{
    if (!path) return NULL;

    /* 找到最后一个 '/' 或 '\' */
    const char *p = strrchr(path, '/');
    const char *q = strrchr(path, '\\');

    const char *last_sep = NULL;
    if (p && q)
        last_sep = (p > q) ? p : q;
    else if (p)
        last_sep = p;
    else
        last_sep = q;

    /* 没有分隔符 */
    if (!last_sep || last_sep == path) {
        char *dot = malloc(2);
        if (dot) {
            dot[0] = '.';
            dot[1] = '\0';
        }
        return dot;
    }

    size_t len = last_sep - path;
    char *parent = malloc(len + 1);
    if (!parent) return NULL;

    memcpy(parent, path, len);
    parent[len] = '\0';
    return parent;
}

static int extract_file(int fd, const char *dst, uint64_t off, uint64_t sz,  uint32_t *crc)
{

    char *parnetpath = get_parent_path(dst);
    if(parnetpath){
        mkdir_p(parnetpath);
        free(parnetpath);
    }

    FILE *fp = fopen(dst, "wb");
    if (!fp) {
        SD_UPGRADE_LOG("errno=%d\n", errno);
        SD_UPGRADE_LOG("##open dst:%s fail\n", dst);
        return -1;
    }
    uint64_t writeSz = 0;
    uint8_t buf[4096];
    size_t r  = 0;
    
    // size_t readSz = sz;
    while (sz > 0) {

        size_t chunk = (sz > sizeof(buf)) ? sizeof(buf) : (size_t)sz;
        r = pread(fd, buf, chunk, off);
            
        if (r <= 0) {
            SD_UPGRADE_LOG("##read pkg failed, offset=%llu, errno=%d\n",
                off, errno);
            fclose(fp);
            return -1;
        }

        *crc = crc32(*crc, buf, r);

        if (fwrite(buf, 1, r, fp) != r) {
            SD_UPGRADE_LOG("fwrite fail, dst=%s\n", dst);
            fclose(fp);
            return -1;
        }
        fflush(fp);
        fsync(fileno(fp));

        off += r;
        sz -= r;
        writeSz += r;

        upgrade_write_size += r;
        int progess = upgrade_write_size*100 / upgrade_total_size;
        upgrade_ui_update_progress(progess, "The upgrade files are being copied...");

    }
    
    DBG_PRINT("####write all szie:%llu, need read size:%llu\n", writeSz, sz);
    fclose(fp);
    char *cmd[100] = {0};
    sprintf(cmd, "chmod 755 %s", dst);
    system(cmd);

    return 0;
}

static int cp_file(const char *src, const char *dst)
{
    uint8_t buf[4096];
    FILE *in = fopen(src, "rb");
    if (!in) return -1;

    FILE *out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }

    while (!feof(in)) {
        size_t r = fread(buf, 1, sizeof(buf), in);
        if (r) fwrite(buf, 1, r, out);
    }

    fclose(in);
    fclose(out);
    return 0;
}

static int cp_dir(const char *src, const char *dst)
{
    mkdir_p(dst);

    DIR *d = opendir(src);
    if (!d) return -1;

    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;

        char s[512], d2[512];
        snprintf(s, sizeof(s), "%s/%s", src, e->d_name);
        snprintf(d2, sizeof(d2), "%s/%s", dst, e->d_name);

        struct stat st;
        lstat(s, &st);

        if (S_ISDIR(st.st_mode))
            cp_dir(s, d2);
        else
            cp_file(s, d2);
    }
    closedir(d);
    return 0;
}

static uint32_t file_crc32(const char *path)
{
    FILE *fp = fopen(path, "rb");
    uint8_t buf[4096];
    uint32_t crc = 0;

    if (!fp) return 0;

    while (!feof(fp)) {
        size_t r = fread(buf, 1, sizeof(buf), fp);
        crc = crc32(crc, buf, r);
    }
    fclose(fp);
    return crc;
}


UPGRADE_INFO do_upgrade(const char *upgrade_file_path)
{
    int fd = open(upgrade_file_path, O_RDONLY);
    if (fd < 0) return UP_FAIL;

    pkg_header_t hdr;
    if (read(fd, &hdr, sizeof(hdr)) != sizeof(hdr))
        goto err;

    DBG_PRINT("========== PKG HEADER ==========\n");
    DBG_PRINT("magic: %.4s\n", hdr.magic);
    DBG_PRINT("pkg_size: %" PRIu64"\n", hdr.pkg_size);
    DBG_PRINT("version: %u.%u\n", hdr.version_major, hdr.version_minor);
    DBG_PRINT("app_size: %u\n", hdr.app_size);
    DBG_PRINT("bt_app_size: %u\n", hdr.bt_app_size);
    DBG_PRINT("body_size: %u\n", hdr.body_size);
    DBG_PRINT("res_count: %u\n", hdr.res_count);
    DBG_PRINT("lib_count: %u\n", hdr.lib_count);
    DBG_PRINT("carplaylib_count: %u\n", hdr.carplaylib_count);
    DBG_PRINT("header_crc: 0x%08X\n", hdr.header_crc);
    DBG_PRINT("body_crc:   0x%08X\n", hdr.body_crc);
    DBG_PRINT("app_crc: 0x%08X\n", hdr.app_crc);
    DBG_PRINT("bt_app_crc:   0x%08X\n", hdr.bt_app_crc);
    DBG_PRINT("res_crc: 0x%08X\n", hdr.res_crc);
    DBG_PRINT("lib_crc:   0x%08X\n", hdr.lib_crc);
    DBG_PRINT("carplaylib_crc: 0x%08X\n", hdr.carplaylib_crc);

    if (memcmp(hdr.magic, PKG_MAGIC, 4)){
        SD_UPGRADE_LOG("magic check fail\n");
        goto err;
    }

    uint32_t hdr_crc_calc = calc_header_crc(&hdr);
    SD_UPGRADE_LOG("header_crc calc: 0x%08X , hdr.header_crc: 0x%08X -> %s\n",
    hdr_crc_calc, hdr.header_crc,
    hdr_crc_calc == hdr.header_crc ? "OK" : "FAIL");
    if (hdr_crc_calc != hdr.header_crc){
        SD_UPGRADE_LOG("header crc check fail\n");
        goto err;
    }
        
    uint32_t body_crc_calc = file_crc(fd, PKG_HEADER_SIZE, hdr.body_size);
    SD_UPGRADE_LOG("body_crc calc:   0x%08X -> %s\n",
           body_crc_calc,
           body_crc_calc == hdr.body_crc ? "OK" : "FAIL");

    if (body_crc_calc != hdr.body_crc){
        SD_UPGRADE_LOG("body crc check fail\n");
        goto err;
    }  

    upgrade_total_size = hdr.body_size;

    spaceCheck();

    mkdir(RES_DIR, 0755);

    uint32_t app_crc = crc32(0L, Z_NULL, 0);
    /* app */
    if (extract_file(fd, APP_PATH, PKG_HEADER_SIZE, hdr.app_size, &app_crc) == -1){
        SD_UPGRADE_LOG("extract_file APP_PATH fail\n");
        goto err;
    }
    app_crc &= 0xFFFFFFFF;
    SD_UPGRADE_LOG("hdr.app_crc:0x%08X, app_crc:0x%08X\n", hdr.app_crc , app_crc);
    if(hdr.app_crc != app_crc){
        
        goto err;;
    }

    uint32_t bt_app_crc = crc32(0L, Z_NULL, 0);
    if (extract_file(fd, BT_APP_PATH, PKG_HEADER_SIZE + hdr.app_size, hdr.bt_app_size, &bt_app_crc) == -1){
        SD_UPGRADE_LOG("extract_file BT_APP_PATH fail\n");
        goto err;
    }  
    bt_app_crc &= 0xFFFFFFFF;
    SD_UPGRADE_LOG("hdr.bt_app_crc:0x%08X, bt_app_crc:0x%08X\n", hdr.bt_app_crc , bt_app_crc);
    if(hdr.bt_app_crc != bt_app_crc){
        
        goto err;;
    }

    spaceCheck();

    /*img resource */
    uint64_t img_idx_off = PKG_HEADER_SIZE + hdr.app_size + hdr.bt_app_size;
    DBG_PRINT("##res count:%d\n", hdr.res_count);
    uint64_t img_res_off = img_idx_off + hdr.res_count * sizeof(pkg_res_index_t);
    uint64_t img_res_size = 0;
    uint32_t img_res_crc = crc32(0L, Z_NULL, 0);
    for (uint32_t i = 0; i < hdr.res_count; i++) {
        pkg_res_index_t idx;
        pread(fd, &idx, sizeof(idx), img_idx_off + i * sizeof(idx));

        char path[256];
        snprintf(path, sizeof(path), "%s/%s", RES_DIR, idx.name);
        DBG_PRINT("##res path:%s,size:%d\n", path, idx.size);

        upgrade_write_size += sizeof(idx);
        int progess = upgrade_write_size*100 / upgrade_total_size;
        upgrade_ui_update_progress(progess, "The upgrade files are being copied...");


        img_res_size += idx.size;
        if (extract_file(fd, path, img_res_off + idx.offset, idx.size, &img_res_crc) == -1){
            SD_UPGRADE_LOG("extract img resource file fail\n");
            goto err;
        }

        spaceCheck();      
    }
    img_res_crc &= 0xFFFFFFFF;
    SD_UPGRADE_LOG("hdr.res_crc:0x%08X, img_res_crc:0x%08X\n", hdr.res_crc , img_res_crc);
    if(hdr.res_crc != img_res_crc){
        
        goto err;;
    }



    /*lib resource */
    // off_t lib_idx_off = PKG_HEADER_SIZE + hdr.app_size + hdr.bt_app_size;
    // uint64_t lib_idx_off = img_res_off + img_res_size;
    uint64_t lib_idx_off = PKG_HEADER_SIZE + hdr.app_size + hdr.bt_app_size + hdr.res_count * sizeof(pkg_res_index_t) + img_res_size;

    SD_UPGRADE_LOG("##lib_count:%d\n", hdr.lib_count);
    uint64_t lib_res_off = PKG_HEADER_SIZE + hdr.app_size + hdr.bt_app_size  + hdr.lib_count * sizeof(pkg_res_index_t);
    uint64_t lib_res_size = 0;
    uint32_t lib_res_crc = crc32(0L, Z_NULL, 0);
    for (uint32_t i = 0; i < hdr.lib_count; i++) {
        pkg_res_index_t idx;
        pread(fd, &idx, sizeof(idx), lib_idx_off + i * sizeof(idx));
        SD_UPGRADE_LOG("##lib_count :name:%s, offset:%d, size:%d\n", idx.name, idx.offset, idx.size);

        char path[256];
        snprintf(path, sizeof(path), "%s/%s", LIB_DIR, idx.name);
        SD_UPGRADE_LOG("##LIB_DIR path:%s,size:%d\n", path, idx.size);

        upgrade_write_size += sizeof(idx);
        int progess = upgrade_write_size*100 / upgrade_total_size;
        upgrade_ui_update_progress(progess, "The upgrade files are being copied...");


        lib_res_size += idx.size;
        if (extract_file(fd, path, lib_res_off + idx.offset, idx.size, &lib_res_crc) == -1){
            SD_UPGRADE_LOG("extract lib resource file fail\n");
            goto err;
        }
        spaceCheck();        
    } 
    lib_res_crc &= 0xFFFFFFFF;
    SD_UPGRADE_LOG("hdr.lib_crc:0x%08X, lib_res_crc:0x%08X\n", hdr.lib_crc , lib_res_crc);
    if(hdr.lib_crc != lib_res_crc){
        
        goto err;;
    }    


    /*carplaylib resource */
    // off_t carplaylib_idx_off = PKG_HEADER_SIZE + hdr.app_size + hdr.bt_app_size;
    // uint64_t carplaylib_idx_off = lib_res_off + lib_res_size;
    uint64_t carplaylib_idx_off = PKG_HEADER_SIZE + hdr.app_size + hdr.bt_app_size + hdr.res_count * sizeof(pkg_res_index_t) + img_res_size + hdr.lib_count * sizeof(pkg_res_index_t) + lib_res_size;
    SD_UPGRADE_LOG("##lib_count:%d\n", hdr.carplaylib_count);
    uint32_t carplaylib_crc = crc32(0L, Z_NULL, 0);
    uint64_t carplaylib_res_off = PKG_HEADER_SIZE + hdr.app_size + hdr.bt_app_size  + hdr.carplaylib_count * sizeof(pkg_res_index_t);
    for (uint32_t i = 0; i < hdr.carplaylib_count; i++) {
        pkg_res_index_t idx;
        pread(fd, &idx, sizeof(idx), carplaylib_idx_off + i * sizeof(idx));

        char path[256];
        snprintf(path, sizeof(path), "%s/%s", CARPLAYLIB_DIR, idx.name);
        SD_UPGRADE_LOG("##res path:%s,size:%d, offset:%d\n", path, idx.size, carplaylib_res_off + idx.offset);

        upgrade_write_size += sizeof(idx);
        int progess = upgrade_write_size*100 / upgrade_total_size;
        upgrade_ui_update_progress(progess, "The upgrade files are being copied...");


        if (extract_file(fd, path, carplaylib_res_off + idx.offset, idx.size, &carplaylib_crc) == -1){
            SD_UPGRADE_LOG("extract carplaylib resource file fail\n");
            goto err;
        }
        spaceCheck();    
    }    
    carplaylib_crc &= 0xFFFFFFFF;
    SD_UPGRADE_LOG("hdr.carplaylib_crc:0x%08X, carplaylib_crc:0x%08X\n", hdr.carplaylib_crc , carplaylib_crc);
    if(hdr.carplaylib_crc != carplaylib_crc){
        
        goto err;;
    }      

    close(fd);
    write_version_file(hdr.version_major, hdr.version_minor);
    sync();
    sleep(3);
    return UP_SUCCESS;

err:
    close(fd);
    return UP_FAIL;
}

void app_upgrade_monitor(void *arg)
{
    SD_UPGRADE_LOG("==========\nSD Upgrade Monitor started, PID: %d\n==========\n", getpid());
    bool last_mount = false;
    while (!g_upgrade_done) {
        bool now = (check_TF_mount() && (access("/dev/mmcblk0", F_OK) == 0));
        
        if (now != last_mount) {
            SD_UPGRADE_LOG("TF mount status: %s\n", now ? "mount" : "umount");
            last_mount = now;
            if (now && check_app_upgrade_file(PKG_PATH)) {
            DBG_PRINT("CarPlay upgrade file exists...\n");
            
            if(check_upgrade_file_version_security(PKG_PATH)){
                if (upgrade_flag_set() == 0) {
                    goto updata;
                }
            }
        }
        }


        usleep(500000);
    }
    if(g_upgrade_done) return;

updata:    
    sync();
    sleep(1);
    SD_UPGRADE_LOG("REBOOTING SYSTEM...\n");
    reboot(RB_AUTOBOOT);
    // system("echo 1 > /dev/watchdog");
    SD_UPGRADE_LOG("=======\nSD Upgrade Monitor exit\n=======\n");
}

void create_app_upgrade_monitor_thread(void)
{
    SD_UPGRADE_LOG("%s:%d\n", __func__, __LINE__);
    if (pthread_create(&upgradeThreadId, NULL,
                       app_upgrade_monitor, NULL) == 0) {
        // pthread_detach(upgradeThreadId);
        SD_UPGRADE_LOG("create_app_upgrade_monitor_thread success\n");
    } else {
        perror("pthread_create failed");
    }
}

void destory_app_upgrade_monitor_thread(void)
{
    SD_UPGRADE_LOG("%s:%d\n", __func__, __LINE__);
    g_upgrade_done = true;
    pthread_join(upgradeThreadId, NULL);

}

