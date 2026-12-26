#include "upgrade_flag.h"
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include "appUp.h"

/* 判断是否为有效结果 */
static int is_valid_result(const char *line)
{
    return (strncmp(line, "SUCCESS", 7) == 0 ||
            strncmp(line, "FAILED:", 7) == 0);
}

upgrade_state_t upgrade_detect(void)
{
    FILE *fp;
    char line[128];

    /* 1. 没有 flag，直接正常启动 */
    if (access(UPGRADE_FLAG, F_OK) != 0) {
        return UPGRADE_NONE;
    }

    /* 2. 读取升级结果 */
    fp = fopen(UPGRADE_RESULT, "r");
    if (!fp) {
        return UPGRADE_ISFLAG;   // flag 存在但无结果 → 异常
    }

    if (!fgets(line, sizeof(line), fp)) {
        fclose(fp);
        return UPGRADE_FAILED;
    }
    fclose(fp);

    if (strncmp(line, "SUCCESS", 7) == 0) {
        return UPGRADE_SUCCESS;
    }

    if (strncmp(line, "FAILED:", 7) == 0) {
        return UPGRADE_FAILED;
    }

    return UPGRADE_ISFLAG;
}

int upgrade_flag_set(void)
{
    int fd;
    char tmp[256];

    snprintf(tmp, sizeof(tmp), "%s.tmp", UPGRADE_FLAG);

    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;

    write(fd, "1", 1);
    fsync(fd);
    close(fd);
    SD_UPGRADE_LOG("Detect upgrade file, upgrade_flag_set\n");
    return rename(tmp, UPGRADE_FLAG);
}

int upgrade_mark_success(void)
{
    FILE *fp;

    fp = fopen(UPGRADE_RESULT, "w");
    if (!fp)
        return -1;

    fprintf(fp, "SUCCESS\n");
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);
    SD_UPGRADE_LOG("Upgrade success, upgrade_mark_success\n");
    return 0;
}

int upgrade_mark_failed(const char *reason)
{
    FILE *fp;

    fp = fopen(UPGRADE_RESULT, "w");
    if (!fp)
        return -1;

    fprintf(fp, "FAILED:%s\n", reason ? reason : "unknown");
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);
    SD_UPGRADE_LOG("Upgrade failed, upgrade_mark_failed\n");
    return 0;
}