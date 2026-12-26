#pragma once

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <sys/types.h>
#include <sstream>
#include <iomanip>
#include <sys/prctl.h>
#include <map>
#include <sys/inotify.h>
#include <limits.h>

#define OLDFILEPATH             "/opt/work/app/carplay/runcarplay"
#define SDCARDUPGRADEFILENAME   "/mnt/extsd/runcarplay"
#define MOUNTPATH               "/mnt/extsd"
#define MOUNTDEVICE             "/dev/mmcblk0"
#define CHECKDIR                "/mnt/extsd/UpgradeBack"

extern "C" {
#include "UpgradeUI.h"
#include "fb_clear.h"
#include "../lvgl-gui/lvgl_main.h"
}

class SDUpgradeMonitor {
private:
    int inotify_fd;
    int mount_watch_fd;
    int file_watch_fd;
    
    bool monitoring_initialized;
    
public:
    SDUpgradeMonitor();
    ~SDUpgradeMonitor();

    std::vector<pid_t> get_pids_by_name(const std::string& process_name);
    std::vector<pid_t> get_pids_by_cmdline(const std::string& cmdline_pattern, int match_mode);
    
    bool copy_file_with_progress(const std::string& src, const std::string& dst);

    void update_progress(int percent, const std::string& message);
    void show_message(const std::string& title, const std::string& message, bool error = false);

    std::string calculate_md5(const std::string& file_path);

    bool verify_upgrade();

    bool check_files(void);

    bool check_jffs2_available_space(const std::string& path, off_t uncompressed_size);

    off_t get_file_size(const std::string& filepath);

    void kill_process(const std::string& process_name);

    void sdcard_upfile_upgrade(void);

    bool is_tfcard_mounted(void);

    bool check_target_file(const char *file_path);

    bool init_inotify_monitor(void);

    void handle_inotify_events(void);

    void monitor_loop(void);

    void start_sd_upgrade_monitor(void);

    bool safe_upgrade_check(void);

};

void start_sd_upgrade_monitor();

bool clear_fb0_all(void);