// #include "../dependencies/SDUpgradeManager.h"

#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <ftw.h>
#include <sys/reboot.h>
#include "upgrade_flag.h"
#include "appUp.h"
#include "pthread.h"
#include "UpgradeUI.h"
#include "lvgl_main.h"
#include <sys/socket.h>
#include <sys/un.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <ftw.h>
#include <dirent.h>
#include <ctype.h>
#include <signal.h>
#include "fb_clear.h"

#define SOCK_PATH "/tmp/ota_notify.sock"
#define BUF_SIZE 64


static void kill_proc_by_name(const char *proc_name)
{
    DIR *dir;
    struct dirent *entry;
    char path[64];
    char comm[64];

    dir = opendir("/proc");
    if (!dir)
        return;

    while ((entry = readdir(dir))) {
        /* 只处理 PID 目录 */
        if (!isdigit(entry->d_name[0]))
            continue;

        snprintf(path, sizeof(path), "/proc/%s/comm", entry->d_name);

        FILE *fp = fopen(path, "r");
        if (!fp)
            continue;

        if (fgets(comm, sizeof(comm), fp)) {
            /* comm 带换行，去掉 */
            comm[strcspn(comm, "\n")] = '\0';

            if (strcmp(comm, proc_name) == 0) {
                pid_t pid = atoi(entry->d_name);
                printf("kill %s (pid=%d)\n", proc_name, pid);
                kill(pid, SIGTERM);
            }
        }

        fclose(fp);
    }

    closedir(dir);
}

static void kill_proc_app(void)
{
    printf("%s:%d\n", __func__, __LINE__);
    kill_proc_by_name("run.config");
    kill_proc_by_name("gocsdk");
    kill_proc_by_name("zlink.sh");
    kill_proc_by_name("z-link");
    kill_proc_by_name("mdnsd");
    kill_proc_by_name("hostapd");
    kill_proc_by_name("udhcpd");
    kill_proc_by_name("wpa_supplicant");
    kill_proc_by_name("runcarplay");
}

static int rm_rf_unlink_cb(const char *fpath,
                          const struct stat *sb,
                          int typeflag,
                          struct FTW *ftwbuf)
{
    int ret;
    const char *type = "???";

    (void)sb;
    (void)ftwbuf;

    switch (typeflag) {
    case FTW_F: type = "file"; break;
    case FTW_D: type = "dir";  break;
    case FTW_DNR: type = "dir(unreadable)"; break;
    case FTW_NS: type = "file(stat failed)"; break;
    }

    ret = remove(fpath);
    if (ret == 0) {
        SD_UPGRADE_LOG("rm %s: %s\n", type, fpath);
        return 0;
    }


    if (errno == ENOENT) {
        return 0;
    }


    SD_UPGRADE_LOG("rm failed [%s]: %s (%s)\n",
                   type, fpath, strerror(errno));

    return -1;   // 继续遍历，不中断
}

static int rm_rf(const char *path)
{
    struct stat st;
    int ret;

    if (!path) {
        SD_UPGRADE_LOG("rm_rf: null path\n");
        return -1;
    }

    if (access(path, F_OK) != 0) {
        DBG_PRINT("rm_rf: path not exist: %s\n", path);
        return 0;   // 不存在不算失败
    }

    if (lstat(path, &st) < 0) {
        SD_UPGRADE_LOG("rm_rf: lstat failed: %s (%s)\n",
                       path, strerror(errno));
        return -1;
    }

    /* 普通文件 / 符号链接：直接删 */
    if (!S_ISDIR(st.st_mode)) {
        if (remove(path) != 0) {
            SD_UPGRADE_LOG("rm_rf: remove file failed: %s (%s)\n",
                           path, strerror(errno));
            return -1;
        }
        DBG_PRINT("rm_rf: removed file %s\n", path);
        return 0;
    }

    /* 目录：用 nftw 递归删 */
    ret = nftw(path, rm_rf_unlink_cb, 64, FTW_DEPTH | FTW_PHYS);
    if (ret != 0) {
        SD_UPGRADE_LOG("rm_rf: failed to remove dir: %s\n", path);
        return -1;
    }

    DBG_PRINT("rm_rf: removed dir %s\n", path);
    return 0;
}

static void do_rm_rf_app_file(void)
{
    SD_UPGRADE_LOG("=== start cleanup old app files ===\n");

    rm_rf(APP_PATH);
    rm_rf(BT_APP_PATH);
    rm_rf(RES_DIR);
    rm_rf(LIB_DIR);
    rm_rf(CARPLAYLIB_DIR);

    SD_UPGRADE_LOG("=== cleanup done ===\n");
}

static void launch_app(void){
    system("chmod 777 /opt/work/app/carplay/gocsdk");
    system("/opt/work/app/carplay/gocsdk > /dev/null 2>&1 &");
    system("chmod 777 /opt/work/app/carplay/carplaylib/zlink.sh");
    
    system("/opt/work/app/carplay/carplaylib/zlink.sh > /dev/null 2>&1 &");
    system("chmod 0777 /opt/work/app/carplay/runcarplay");
    system("/opt/work/app/carplay/runcarplay &");
}

static int run_cmd(const char *cmd) {
    printf("[Upgrade] 执行: %s\n", cmd);
    int ret = system(cmd);
    if (ret != 0) {
        fprintf(stderr, "[Upgrade] 命令失败 (%d): %s\n", ret, cmd);
        return -1;
    }
    return 0;
}

int main(int argc, char* argv[]) { 
    if(!check_TF_mount() || !check_app_upgrade_file(PKG_PATH)){
        if(!check_upgrade_file_version_security(PKG_PATH)){
            if(upgrade_detect() == UPGRADE_ISFLAG){
                unlink(UPGRADE_FLAG);
                unlink(UPGRADE_RESULT);
            }
        }
    }

    upgrade_state_t state = upgrade_detect();
    switch (state) {
    case UPGRADE_NONE:
        SD_UPGRADE_LOG("Normal boot\n");
        // launch_app();
        break;
    case UPGRADE_SUCCESS:
        SD_UPGRADE_LOG("Upgrade success, commit and clear flag\n");

        // launch_app();

        // unlink(UPGRADE_FLAG);
        // unlink(UPGRADE_RESULT);
        break;
    case UPGRADE_FAILED:
        SD_UPGRADE_LOG("Upgrade failed, enter recovery mode\n");
    case UPGRADE_ISFLAG:
        SD_UPGRADE_LOG("Upgrade ISFLAG, enter recovery mode\n");
        if(check_TF_mount() && check_app_upgrade_file(PKG_PATH)){
            if(check_upgrade_file_version_security(PKG_PATH)){
                run_cmd("touch /tmp/disable_reboot.flag");
                
                upgrade_mark_failed("flash_write_error");

                LvglService(1440, 720);

                for (int i = 0; i < 200; i++) {
                    if (upgrade_ui_is_ready()) {
                        break;
                    }
                    usleep(10000);
                }

                upgrade_ui_update_progress(0, "Start upgrade process...");
                upgrade_ui_update_progress(0, "Delet old file...");

                do_rm_rf_app_file();
                
                upgrade_ui_update_progress(0, "The upgrade files are being copied...");

                if (do_upgrade(PKG_PATH) == UP_SUCCESS) {
                    upgrade_mark_success();
                    
                    upgrade_ui_update_progress(100, "Upgrade successful");
                    sleep(2);
                    upgrade_ui_show_message("Upgrade successful", "Upgrade completed, please wait for the device to restart", false);

                    goto success;
                } else {
                    upgrade_mark_failed("flash_write_error");

                    upgrade_ui_update_progress(0, "Upgrade verification failed");
                    sleep(1);
                    upgrade_ui_show_message("Upgrade failed", "File verification failed, please check the file and reboot device", true);
                }
            }
            
        }else{

        }
        break;
    }

    create_app_upgrade_monitor_thread();

    int server_fd, client_fd;
    struct sockaddr_un addr;
    char buf[BUF_SIZE];

    SD_UPGRADE_LOG("[UPGRADE] Starting, waiting for download notification...\n");

    /* 删除旧 socket 文件 */
    unlink(SOCK_PATH);

    /* 创建 UDS */
    server_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("[UPGRADE] socket");
        return -1;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strcpy(addr.sun_path, SOCK_PATH);

    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("[UPGRADE] bind");
        close(server_fd);
        return -1;
    }

    /* 设置权限，让其他进程可连接 */
    chmod(SOCK_PATH, 0666);

    if (listen(server_fd, 5) < 0) {
        perror("[UPGRADE] listen");
        close(server_fd);
        return -1;
    }

    SD_UPGRADE_LOG("[UPGRADE] Listening on %s\n", SOCK_PATH);


    while(1){
        sleep(1);
        client_fd = accept(server_fd, NULL, NULL);
        if (client_fd < 0) {
            perror("[UPGRADE] accept");
            continue;
        }

        memset(buf, 0, sizeof(buf));
        ssize_t n = recv(client_fd, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            SD_UPGRADE_LOG("[UPGRADE] Received: %s\n", buf);

            if (strncmp(buf, "DOWNLOAD_DONE", 14) == 0) {
                printf("[UPGRADE] Download completed, starting upgrade...\n");
                if(check_app_upgrade_file(OTA_PKG_PATH)){
                    if(check_upgrade_file_version_security(OTA_PKG_PATH)){
                        upgrade_flag_set();
                        upgrade_mark_failed("flash_write_error");

                        clear_fb0_all();

                        run_cmd("touch /tmp/disable_reboot.flag");

                        kill_proc_app();
                        destory_app_upgrade_monitor_thread();
                        sleep(3);

                        LvglService(1440, 720);

                        for (int i = 0; i < 200; i++) {
                            if (upgrade_ui_is_ready()) {
                                break;
                            }
                            usleep(10000);
                        }

                        upgrade_ui_update_progress(0, "Start upgrade process...");
                        upgrade_ui_update_progress(0, "Delet old file...");

                        do_rm_rf_app_file();
                        
                        upgrade_ui_update_progress(0, "The upgrade files are being copied...");

                        if (do_upgrade(OTA_PKG_PATH) == UP_SUCCESS) {
                            upgrade_mark_success();
                            
                            upgrade_ui_update_progress(100, "Upgrade successful");
                            sleep(2);
                            upgrade_ui_show_message("Upgrade successful", "Upgrade completed, please wait for the device to restart", false);

                            goto success;
                        } else {
                            upgrade_mark_failed("flash_write_error");

                            upgrade_ui_update_progress(0, "Upgrade verification failed");
                            sleep(1);
                            upgrade_ui_show_message("Upgrade failed", "File verification failed, please check the file and reboot device", true);
                        }
                    }
                    
                }else{

                }
                
            }
        }

        close(client_fd);
    }


success:
    close(client_fd);
    close(server_fd);
    unlink(SOCK_PATH);
    system("chmod 777 /opt/work/app/carplay/gocsdk");
    system("chmod 777 /opt/work/app/carplay/carplaylib/zlink.sh");
    system("chmod 0777 /opt/work/app/carplay/runcarplay");

    sleep(3);
    // system("echo 1 > /dev/watchdog");

    reboot(RB_AUTOBOOT);
  
while(1){
        sleep(5);
    }
    return 0;
}