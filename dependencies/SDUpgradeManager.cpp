#include "SDUpgradeManager.h"
#include <sys/sysinfo.h>
#include <fstream>
#include <sstream>
#include <sys/reboot.h>
#include <linux/reboot.h>
#include <sys/inotify.h>
#include <algorithm>
#include <poll.h>
#include <cerrno>


SDUpgradeMonitor::SDUpgradeMonitor() : 
    inotify_fd(-1),
    mount_watch_fd(-1),
    file_watch_fd(-1),
    monitoring_initialized(false) {
}

SDUpgradeMonitor::~SDUpgradeMonitor() {
    if (file_watch_fd >= 0) {
        inotify_rm_watch(inotify_fd, file_watch_fd);
    }
    if (mount_watch_fd >= 0) {
        inotify_rm_watch(inotify_fd, mount_watch_fd);
    }
    if (inotify_fd >= 0) {
        close(inotify_fd);
    }
}

bool SDUpgradeMonitor::init_inotify_monitor(void) {
    inotify_fd = inotify_init1(IN_NONBLOCK);
    if (inotify_fd < 0) {
        fprintf(stderr, "Failed to initialize inotify: %s\n", strerror(errno));
        return false;
    }

    if (access(MOUNTPATH, F_OK) == 0) {
        mount_watch_fd = inotify_add_watch(inotify_fd, MOUNTPATH, 
                                         IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM);
        if (mount_watch_fd < 0) {
            fprintf(stderr, "Failed to add watch for mount point: %s\n", strerror(errno));
        }

        if (check_target_file(SDCARDUPGRADEFILENAME)) {
            file_watch_fd = inotify_add_watch(inotify_fd, SDCARDUPGRADEFILENAME,
                                            IN_MODIFY | IN_CLOSE_WRITE | IN_MOVE_SELF | IN_DELETE_SELF);
            if (file_watch_fd < 0) {
                fprintf(stderr, "Failed to add watch for upgrade file: %s\n", strerror(errno));
            } else {
                printf("Monitoring upgrade file: %s\n", SDCARDUPGRADEFILENAME);
            }
        }
    } else {
        std::string parent_dir = MOUNTPATH;
        size_t pos = parent_dir.find_last_of('/');
        if (pos != std::string::npos) {
            parent_dir = parent_dir.substr(0, pos);
            if (!parent_dir.empty()) {
                mount_watch_fd = inotify_add_watch(inotify_fd, parent_dir.c_str(),
                                                 IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM);
            }
        }
    }
    
    monitoring_initialized = true;
    return true;
}

void SDUpgradeMonitor::handle_inotify_events(void) {
    char buffer[4096] __attribute__ ((aligned(__alignof__(struct inotify_event))));

    ssize_t len = read(inotify_fd, buffer, sizeof(buffer));
    
    if (len < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            fprintf(stderr, "Error reading inotify events: %s\n", strerror(errno));
        }
        return;
    }
    
    for (char *ptr = buffer; ptr < buffer + len; ) {
        struct inotify_event *event = (struct inotify_event *)ptr;

        if (event->wd == mount_watch_fd) {
            if (event->mask & IN_CREATE || event->mask & IN_MOVED_TO) {
                if (event->len > 0 && strcmp(event->name, "runcarplay") == 0) {
                    printf("Upgrade file created/moved to mount point\n");

                    usleep(500000);

                    if (safe_upgrade_check()) {
                        sdcard_upfile_upgrade();
                    }
                }
            } else if (event->mask & IN_DELETE || event->mask & IN_MOVED_FROM) {
                if (event->len > 0 && strcmp(event->name, "runcarplay") == 0) {
                    printf("Upgrade file removed from mount point\n");
                    if (file_watch_fd >= 0) {
                        inotify_rm_watch(inotify_fd, file_watch_fd);
                        file_watch_fd = -1;
                    }
                }
            }
        }
        else if (event->wd == file_watch_fd) {
            if ((event->mask & IN_MODIFY) || (event->mask & IN_CLOSE_WRITE)) {
                printf("Upgrade file modified/closed after write\n");
                usleep(1000000);
                if (safe_upgrade_check()) {
                    sdcard_upfile_upgrade();
                }
            } else if (event->mask & IN_DELETE_SELF || event->mask & IN_MOVE_SELF) {
                printf("Upgrade file deleted/moved\n");
                file_watch_fd = -1;
            }
        }
        
        ptr += sizeof(struct inotify_event) + event->len;
    }
}


bool SDUpgradeMonitor::safe_upgrade_check(void) {
    if (!is_tfcard_mounted()) {
        printf("SD card not mounted, ignoring event (possible physical removal)\n");
        return false;
    }

    if (!check_target_file(SDCARDUPGRADEFILENAME)) {
        printf("Upgrade file no longer exists, ignoring event\n");
        return false;
    }

    struct stat st;
    if (stat(SDCARDUPGRADEFILENAME, &st) != 0) {
        printf("Failed to stat upgrade file\n");
        return false;
    }
    
    if (st.st_size < 1024) {
        printf("Upgrade file too small (%ld bytes), ignoring\n", (long)st.st_size);
        return false;
    }

    std::string md5_1 = calculate_md5(SDCARDUPGRADEFILENAME);
    usleep(200000);
    std::string md5_2 = calculate_md5(SDCARDUPGRADEFILENAME);
    
    if (md5_1.empty() || md5_2.empty()) {
        printf("Failed to calculate MD5, file may be in use\n");
        return false;
    }
    
    if (md5_1 != md5_2) {
        printf("File MD5 not stable, still being written\n");
        return false;
    }

    return check_files();
}

std::vector<pid_t> SDUpgradeMonitor::get_pids_by_cmdline(
    const std::string& cmdline_pattern, 
    int match_mode) 
{
    std::vector<pid_t> pids;
    DIR* proc_dir = opendir("/proc");
    
    if (!proc_dir) {
        fprintf(stderr, "无法打开/proc目录\n");
        return pids;
    }
    
    struct dirent* entry;
    while ((entry = readdir(proc_dir)) != nullptr) {
        if (entry->d_type == DT_DIR && isdigit(entry->d_name[0])) {
            pid_t pid = atoi(entry->d_name);
            
            std::string cmdline_path = std::string("/proc/") + entry->d_name + "/cmdline";
            std::ifstream cmdline_file(cmdline_path, std::ios::binary);
            
            if (cmdline_file) {
                std::ostringstream ss;
                ss << cmdline_file.rdbuf();
                std::string cmdline_content = ss.str();
                
                if (cmdline_content.empty()) {
                    continue;
                }
                
                std::replace(cmdline_content.begin(), cmdline_content.end(), '\0', ' ');
                
                size_t start = cmdline_content.find_first_not_of(" ");
                size_t end = cmdline_content.find_last_not_of(" ");
                if (start != std::string::npos && end != std::string::npos) {
                    cmdline_content = cmdline_content.substr(start, end - start + 1);
                } else {
                    cmdline_content.clear();
                }
                
                bool match = false;
                
                switch (match_mode) {
                    case 0:
                        if (cmdline_content.find(cmdline_pattern) != std::string::npos) {
                            match = true;
                        }
                        break;
                        
                    case 1:
                        if (cmdline_content == cmdline_pattern) {
                            match = true;
                        }
                        break;
                    default:
                        break;
                }
                
                if (match) {
                    pids.push_back(pid);
                }
            }
        }
    }
    
    closedir(proc_dir);
    return pids;
}

void SDUpgradeMonitor::kill_process(const std::string& process_name) {
    printf("[KILL] Attempting to kill process pattern: %s, self PID: %d\n",
           process_name.c_str(), getpid());

    std::vector<pid_t> pids = get_pids_by_cmdline(process_name, 0);
    if (pids.empty()) {
        printf("[KILL] No running process found: %s\n", process_name.c_str());
        return;
    }
    
    for (pid_t pid : pids) {
        if (pid == getpid()) {
            printf("[KILL] Skipping self (PID: %d)\n", pid);
            continue;
        }
        
        printf("[KILL] Target: %s (PID: %d)\n", process_name.c_str(), pid);
        
        if (kill(pid, SIGTERM) == 0) {
            printf("[KILL] Sent SIGTERM to PID %d\n", pid);
        } else {
            int term_errno = errno;
            printf("[KILL] SIGTERM failed for PID %d, errno=%d (%s)\n",
                   pid, term_errno, strerror(term_errno));
            if (term_errno == ESRCH) {
                printf("[KILL] PID %d already exited before SIGTERM\n", pid);
                continue;
            }
        }
        
        bool terminated = false;
        for (int i = 0; i < 10; i++) {
            errno = 0;
            if (kill(pid, 0) != 0) {
                if (errno == ESRCH) {
                    printf("[KILL] PID %d terminated after SIGTERM (wait %d/10)\n", pid, i + 1);
                    terminated = true;
                    break;
                }
                if (errno == EPERM) {
                    printf("[KILL] PID %d exists but no permission to probe (EPERM)\n", pid);
                } else {
                    printf("[KILL] Probe kill(pid,0) failed for PID %d, errno=%d (%s)\n",
                           pid, errno, strerror(errno));
                }
                break;
            }
            usleep(100000);
        }

        if (!terminated) {
            errno = 0;
            if (kill(pid, 0) == 0) {
                printf("[KILL] PID %d still alive after SIGTERM, sending SIGKILL\n", pid);
                if (kill(pid, SIGKILL) == 0) {
                    printf("[KILL] Sent SIGKILL to PID %d\n", pid);
                } else {
                    printf("[KILL] SIGKILL failed for PID %d, errno=%d (%s)\n",
                           pid, errno, strerror(errno));
                }
            } else if (errno == ESRCH) {
                printf("[KILL] PID %d exited before SIGKILL fallback\n", pid);
            } else {
                printf("[KILL] Final probe for PID %d failed, errno=%d (%s)\n",
                       pid, errno, strerror(errno));
            }
            usleep(50000);
        }
    }
    printf("[KILL] Finished process pattern: %s\n", process_name.c_str());
}

std::string SDUpgradeMonitor::calculate_md5(const std::string& file_path) {
    std::string cmd = "md5sum \"" + file_path + "\" 2>/dev/null | cut -d' ' -f1";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return "";
    
    char buffer[128];
    std::string result = "";
    while (fgets(buffer, sizeof(buffer), pipe) != NULL) {
        result += buffer;
    }
    pclose(pipe);

    if (!result.empty() && result[result.length()-1] == '\n') {
        result.erase(result.length()-1);
    }
    
    return result;
}

bool SDUpgradeMonitor::check_files(void) {
    if (!is_tfcard_mounted() && !check_target_file(SDCARDUPGRADEFILENAME)) {
        printf("Cannot check up file\n");
        return false;
    }

    mkdir(CHECKDIR, 0755);

    std::string old_md5 = calculate_md5(OLDFILEPATH);
    std::string new_md5 = calculate_md5(SDCARDUPGRADEFILENAME);

    if (old_md5 == new_md5) {
        return false;
    }

    std::string new_md5_path = CHECKDIR;
                new_md5_path += "/runcarplay_new.md5";
    std::ofstream md5_file(new_md5_path);
    if (md5_file) {
        md5_file << new_md5 << std::endl;
        md5_file.close();
    }
    return true;
}

bool SDUpgradeMonitor::verify_upgrade() {
    std::string before_upgrade_md5_file = CHECKDIR;
                before_upgrade_md5_file += "/runcarplay_new.md5";
    std::ifstream md5_file(before_upgrade_md5_file);
    std::string before_upgrade_md5;
    if (md5_file) {
        std::getline(md5_file, before_upgrade_md5);
        md5_file.close();
    } else {
        printf("Cannot read expected MD5 from backup\n");
        return false;
    }

    std::string after_upgrade_md5 = calculate_md5(OLDFILEPATH);

    return (after_upgrade_md5 == before_upgrade_md5);
}

void SDUpgradeMonitor::update_progress(int percent, const std::string& message) {
    printf("Progress: %d%% - %s\n", percent, message.c_str());
    upgrade_ui_update_progress(percent, message.c_str());
}

void SDUpgradeMonitor::show_message(const std::string& title, const std::string& message, bool error) {
    printf("%s: %s\n", title.c_str(), message.c_str());
    upgrade_ui_show_message(title.c_str(), message.c_str(), error);
}

bool SDUpgradeMonitor::copy_file_with_progress(const std::string& src, const std::string& dst) {
    printf("Copying from %s to %s\n", src.c_str(), dst.c_str());

    update_progress(0, "Preparing to copy file...");

    int src_fd = open(src.c_str(), O_RDONLY);
    if (src_fd < 0) {
        printf("Failed to open source file: %s\n", strerror(errno));
        update_progress(0, "Failed to open the source file");
        return false;
    }

    struct stat st;
    if (fstat(src_fd, &st) < 0) {
        printf("Failed to get file size: %s\n", strerror(errno));
        close(src_fd);
        update_progress(0, "Failed to obtain the file size");
        return false;
    }
    
    off_t total_size = st.st_size;
    off_t copied_size = 0;
    
    printf("File size: %ld bytes\n", (long)total_size);
    update_progress(0, "Start copying files...");
    
    std::string dir = dst.substr(0, dst.find_last_of('/'));
    mkdir(dir.c_str(), 0755);
    
    int dst_fd = open(dst.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (dst_fd < 0) {
        printf("Failed to create destination file: %s\n", strerror(errno));
        close(src_fd);
        update_progress(0, "Failed to create the target file");
        return false;
    }
    
    char buffer[131072];
    ssize_t bytes_read;
    
    long last_reported_progress = -1;

    while ((bytes_read = read(src_fd, buffer, sizeof(buffer))) > 0) {
        ssize_t total_written = 0;
        while (total_written < bytes_read) {
            ssize_t bytes_written = write(dst_fd, buffer + total_written, bytes_read - total_written);
            if (bytes_written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                printf("Write error: %s\n", strerror(errno));
                close(src_fd);
                close(dst_fd);
                update_progress(0, "Failed to write to the file");
                return false;
            }
            if (bytes_written == 0) {
                printf("Write returned 0 (unexpected)\n");
                close(src_fd);
                close(dst_fd);
                update_progress(0, "Failed to write to the file");
                return false;
            }
            total_written += bytes_written;
        }

        copied_size += bytes_read;
        int progress = (copied_size * 100) / total_size;

        if (progress != last_reported_progress) {
            last_reported_progress = progress;
            update_progress(progress, "The file is being upgrade...");
        }
    }
    
    close(src_fd);
    close(dst_fd);
    
    if (bytes_read < 0) {
        printf("Read error: %s\n", strerror(errno));
        update_progress(0, "Failed to read the file");
        return false;
    }
    
    chmod(dst.c_str(), 0755);
    
    struct stat dst_st;
    if (stat(dst.c_str(), &dst_st) == 0 && dst_st.st_size == total_size) {
        printf("File copied successfully, size verified\n");
        update_progress(100, "File copy completed");
        return true;
    } else {
        printf("File size mismatch after copy\n");
        update_progress(0, "File size verification failed");
        return false;
    }
}

void SDUpgradeMonitor::sdcard_upfile_upgrade(void) {
    if (!check_files()) {
        return;
    }

    printf("=== STARTING sdcard_upfile_upgrade() PROCESS ===\n");
    printf("SDCARD UPGRADE FILE FOUND - STARTING UPGRADE\n");

    system("echo setbl> /sys/kernel/debug/dispdbg/command; echo lcd0 > /sys/kernel/debug/dispdbg/name; echo 255 > /sys/kernel/debug/dispdbg/param; echo 1 > /sys/kernel/debug/dispdbg/start");
 
    std::ofstream flagfile("/tmp/disable_reboot.flag");
    flagfile << "disable" << std::endl;
    flagfile.close();

#if 0
    std::vector<std::string> processes_to_kill = {
        "/opt/work/app/run.config", 
        // "/opt/work/app/carplay/gocsdk", 
        "runcarplay"
    };
#else
    std::vector<std::string> processes_to_kill = {
        "/opt/work/app/run.config",         
        "/opt/work/app/carplay/gocsdk",     
        "zlink.sh",                         
        "z-link",                           
        "mdnsd",                            
        "hostapd",                          
        "udhcpd",                           
        "wpa_supplicant",                   
        "runcarplay"                        
    };
#endif

    printf("Stopping related processes...\n");
    for (const auto& proc_name : processes_to_kill) {
        kill_process(proc_name);
    }

    // clear_fb0_all();

    printf("222\n");
    sleep(2);
    printf("111\n");
    LvglService(1440, 720);

    printf("666\n");
    for (int i = 0; i < 200; i++) {
        if (upgrade_ui_is_ready()) {
            break;
        }
        usleep(10000);
    }

    update_progress(0, "Start upgrade process...");

    // system("echo disp0 > /sys/kernel/debug/dispdbg/name; echo blank > /sys/kernel/debug/dispdbg/command; echo 0 > /sys/kernel/debug/dispdbg/param; echo 1 > /sys/kernel/debug/dispdbg/start");
    sleep(1);
    system("echo setbl> /sys/kernel/debug/dispdbg/command; echo lcd0 > /sys/kernel/debug/dispdbg/name; echo 0 > /sys/kernel/debug/dispdbg/param; echo 1 > /sys/kernel/debug/dispdbg/start");

    update_progress(0, "Delet old file...");
    std::string old_file = OLDFILEPATH;
    printf("Removing old file: %s\n", old_file.c_str());
    if (unlink(old_file.c_str()) == 0) {
        printf("Old file removed successfully\n");
    }
    sync();
    sleep(1);

    update_progress(0, "The upgrade files are being copied...");
    std::string src_file = SDCARDUPGRADEFILENAME;
    std::string dst_file = OLDFILEPATH;

    if (copy_file_with_progress(src_file, dst_file)) {
        update_progress(100, "File copy completed, verifying now...");
        if (verify_upgrade()) {
            printf("=== UPGRADE SUCCESSFULLY ===\n");
            update_progress(100, "Upgrade successful");
            sleep(1);
            show_message("Upgrade successful", "Upgrade completed, please wait for the device to restart", false);
        } else {
            printf("=== UPGRADE VERIFICATION FAILED ===\n");
            update_progress(0, "Upgrade verification failed");
            sleep(1);
            show_message("Upgrade failed", "File verification failed, please check the file and reboot device", true);
        }
    } else {
        printf("=== UPGRADE FAILED ===\n");
        update_progress(0, "Upgrade copy failed");
        sleep(1);
        show_message("Upgrade failed", "File verification failed, please check the file and reboot device", true);
    }

    sync();
    // sleep(2);
    printf("REBOOTING SYSTEM...\n");
    // reboot(RB_AUTOBOOT);
    system("echo 1 > /dev/watchdog");
    // reboot(LINUX_REBOOT_CMD_RESTART);
}

bool SDUpgradeMonitor::is_tfcard_mounted(void) {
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
            if (strcmp(mount_point, MOUNTPATH) == 0) {
                ret = true;
                break;
            }
        }
    }
    fclose(fp);
    return ret;
}

bool SDUpgradeMonitor::check_target_file(const char *file_path) {
    struct stat buffer;
    bool exists = (stat(file_path, &buffer) == 0);
    return exists;
}

#if 0
void SDUpgradeMonitor::monitor_loop(void) {
    if (!init_inotify_monitor()) {
        fprintf(stderr, "Failed to initialize inotify, falling back to polling mode\n");
        while (true) {
            if (is_tfcard_mounted() && check_target_file(SDCARDUPGRADEFILENAME)) {
                if (safe_upgrade_check()) {
                    sdcard_upfile_upgrade();
                }
            }
            sleep(1);
        }
    }
    
    struct pollfd fds[1];
    fds[0].fd = inotify_fd;
    fds[0].events = POLLIN;
    
    printf("Inotify monitor initialized successfully\n");
    printf("Waiting for upgrade file events...\n");
    
    while (true) {
        int poll_count = poll(fds, 1, 1000);
        
        if (poll_count < 0) {
            fprintf(stderr, "Poll error: %s\n", strerror(errno));
            sleep(1);
            continue;
        }
        
        if (poll_count == 0) {
            static bool last_mount_state = false;
            bool current_mount_state = is_tfcard_mounted();
            
            if (last_mount_state != current_mount_state) {
                printf("Mount state changed: %d -> %d\n", last_mount_state, current_mount_state);

                if (file_watch_fd >= 0) {
                    inotify_rm_watch(inotify_fd, file_watch_fd);
                    file_watch_fd = -1;
                }
                
                if (current_mount_state) {
                    if (check_target_file(SDCARDUPGRADEFILENAME)) {
                        file_watch_fd = inotify_add_watch(inotify_fd, SDCARDUPGRADEFILENAME,
                                                        IN_MODIFY | IN_CLOSE_WRITE | IN_MOVE_SELF | IN_DELETE_SELF);
                        if (file_watch_fd >= 0) {
                            printf("Re-monitored upgrade file\n");
                        }
                    }
                }
                
                last_mount_state = current_mount_state;
            }
            continue;
        }

        if (fds[0].revents & POLLIN) {
            handle_inotify_events();
        }
    }
}
#else

void SDUpgradeMonitor::monitor_loop(void) {
    printf("==========================================\n");
    printf("SD Upgrade Monitor Started (inotify mode)\n");
    printf("Monitor PID: %d\n", getpid());
    printf("Process Name: XbsHyUpgrade\n");
    printf("==========================================\n");

    if (is_tfcard_mounted() && check_target_file(SDCARDUPGRADEFILENAME)) {
        printf("Initial check: Upgrade file exists at startup\n");
        if (safe_upgrade_check()) {
            sdcard_upfile_upgrade();
        }
    }

    if (!init_inotify_monitor()) {
        fprintf(stderr, "Failed to initialize inotify, falling back to polling mode\n");
        while (true) {
            if (is_tfcard_mounted() && check_target_file(SDCARDUPGRADEFILENAME)) {
                if (safe_upgrade_check()) {
                    sdcard_upfile_upgrade();
                }
            }
            sleep(1);
        }
    }
    
    struct pollfd fds[1];
    fds[0].fd = inotify_fd;
    fds[0].events = POLLIN;
    
    printf("Inotify monitor initialized successfully\n");
    printf("Waiting for upgrade file events...\n");
    
    while (true) {
        int poll_count = poll(fds, 1, 1000);
        if (poll_count < 0) {
            fprintf(stderr, "Poll error: %s\n", strerror(errno));
            sleep(1);
            continue;
        }
        
        if (poll_count == 0) {
            static bool last_mount_state = false;
            bool current_mount_state = is_tfcard_mounted();
            
            if (last_mount_state != current_mount_state) {
                printf("Mount state changed: %d -> %d\n", last_mount_state, current_mount_state);
                
                if (file_watch_fd >= 0) {
                    inotify_rm_watch(inotify_fd, file_watch_fd);
                    file_watch_fd = -1;
                }
                
                if (current_mount_state) {
                    if (check_target_file(SDCARDUPGRADEFILENAME)) {
                        file_watch_fd = inotify_add_watch(inotify_fd, SDCARDUPGRADEFILENAME,
                                                        IN_MODIFY | IN_CLOSE_WRITE | IN_MOVE_SELF | IN_DELETE_SELF);
                        if (file_watch_fd >= 0) {
                            printf("Re-monitored upgrade file\n");
                            if (safe_upgrade_check()) {
                                sdcard_upfile_upgrade();
                            }
                        }
                    }
                }
                
                last_mount_state = current_mount_state;
            }
            continue;
        }

        if (fds[0].revents & POLLIN) {
            handle_inotify_events();
        }
    }
}
#endif

void start_sd_upgrade_monitor(void) {
    prctl(PR_SET_NAME, "XbsHyUpgrade", 0, 0, 0);
    printf("hyby upgrade version 2026/02/05 (inotify mode)\n");
    printf("SD Upgrade Monitor started, PID: %d\n", getpid());

    SDUpgradeMonitor monitor;
    monitor.monitor_loop();
}