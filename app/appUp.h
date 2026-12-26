#pragma once

#include <stdint.h>
#include <stdbool.h>

/*pkg 结构
[ 64B header ]
[ app binary ]
[ index entries ]
[ resource data ]
*/
#ifdef __cplusplus
extern "C" {
#endif

// #define DBG_ENABLE

#ifdef DBG_ENABLE 
#define DBG_PRINT(fmt, ...) \
    do { \
        printf("[UPG][%s:%d] " fmt "\n", \
               __FUNCTION__, __LINE__, ##__VA_ARGS__); \
    } while (0)
#else
    #define DBG_PRINT(fmt, ...) do {} while(0)
#endif

#define SD_UPGRADE_LOG(fmt, ...) \
    printf("[SDUpgrade] " fmt, ##__VA_ARGS__)

#define PKG_MAGIC        "BYJY"
#define PKG_HEADER_SIZE 96

#define UPGRADE_INFO_FILE "/opt/work/app/upgrade_info.txt" 

#define TF_MOUNT_POINT "/mnt/extsd"
#define PKG_PATH      "/mnt/extsd/carplay_upgrade.pkg"
#define APP_PATH      "/opt/work/app/carplay/runcarplay"
#define BT_APP_PATH     "/opt/work/app/carplay/gocsdk"
#define LIB_DIR    "/opt/work/app/carplay/lib"
#define CARPLAYLIB_DIR    "/opt/work/app/carplay/carplaylib"
#define RES_DIR       "/opt/work/app/carplay/image_resources"
#define OTA_PKG_PATH      "/tmp/carplay_upgrade.pkg"


typedef struct
{
    unsigned short nYear;
    unsigned char nMonth;
    unsigned char nDay;
    unsigned char nHour;
    unsigned char nMinute;
    unsigned char nSecond;
    unsigned char nWeek;
}TTime;

typedef struct {
    uint8_t  magic[4];
    uint64_t pkg_size;
    uint16_t version_major;
    uint16_t version_minor;
    uint64_t app_size;          
    uint64_t bt_app_size;       
    uint64_t body_size;         
    uint32_t res_count;
    uint32_t lib_count;
    uint32_t carplaylib_count;
    uint32_t header_crc;
    uint32_t body_crc;
    uint32_t app_crc;
    uint32_t bt_app_crc;
    uint32_t res_crc;
    uint32_t lib_crc;
    uint32_t carplaylib_crc;
    uint8_t  reserved[16];
} __attribute__((packed)) pkg_header_t;


typedef struct {
    uint8_t  name[32];
    uint64_t offset;
    uint64_t size;
} __attribute__((packed)) pkg_res_index_t;

typedef enum{
    UPDATA_START,
    UPDATA_OK,
    UPDATA_FAIL,
}UPDATA_STATE;

typedef enum{
    UP_SUCCESS,
    UP_FAIL,
}UPGRADE_INFO;

bool check_TF_mount(void);
bool check_app_upgrade_file(const char *upgrade_file_path);
int check_upgrade_file_version_security(const char *upgrade_file_path);

UPGRADE_INFO do_upgrade(const char *upgrade_file_path);
void create_app_upgrade_monitor_thread();
void destory_app_upgrade_monitor_thread(void);

#ifdef __cplusplus
}

#endif