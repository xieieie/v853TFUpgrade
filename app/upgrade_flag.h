#ifndef UPGRADE_FLAG_H
#define UPGRADE_FLAG_H

#ifdef __cplusplus
extern "C" {
#endif

#define UPGRADE_FLAG     "/opt/work/app/upgrade_flag.txt"
#define UPGRADE_RESULT   "/opt/work/app/upgrade_result.txt"

typedef enum {
    UPGRADE_NONE = 0,     // 无升级请求
    UPGRADE_SUCCESS,      // 升级成功
    UPGRADE_FAILED,        // 升级失败
    UPGRADE_ISFLAG
} upgrade_state_t;

/*
 * 上电检测接口（只读）
 */
upgrade_state_t upgrade_detect(void);

/*
 * 升级程序接口
 */
int upgrade_flag_set(void);
int upgrade_mark_success(void);
int upgrade_mark_failed(const char *reason);



#ifdef __cplusplus
}
#endif
#endif