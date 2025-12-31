#include "../../include/persistence.h"
#include "../../include/logger.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

static int ensure_parent_directory(const char *path) {
    if (!path || !*path) {
        return ERR_INVALID_REQUEST;
    }

    char dir[MAX_PATH_LENGTH];
    SAFE_STRNCPY(dir, path, sizeof(dir));

    char *slash = strrchr(dir, '/');
    if (!slash) {
        return ERR_OK;
    }

    *slash = '\0';
    if (dir[0] == '\0') {
        return ERR_OK;
    }

    return persistence_mkdir_p(dir);
}

int persistence_mkdir_p(const char *path) {
    if (!path || !*path) {
        return ERR_INVALID_REQUEST;
    }

    char buffer[MAX_PATH_LENGTH];
    SAFE_STRNCPY(buffer, path, sizeof(buffer));

    size_t len = strlen(buffer);
    if (len == 0) {
        return ERR_INVALID_REQUEST;
    }

    if (buffer[len - 1] == '/') {
        buffer[len - 1] = '\0';
    }

    for (char *p = buffer + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (buffer[0] != '\0') {
                if (mkdir(buffer, 0755) != 0 && errno != EEXIST) {
                    return ERR_INTERNAL_ERROR;
                }
            }
            *p = '/';
        }
    }

    if (mkdir(buffer, 0755) != 0 && errno != EEXIST) {
        return ERR_INTERNAL_ERROR;
    }

    return ERR_OK;
}

int persistence_atomic_write(const char *target_path,
                             const char *tmp_suffix,
                             PersistenceWriteCallback write_cb,
                             void *ctx) {
    if (!target_path || !write_cb) {
        return ERR_INVALID_REQUEST;
    }

    int rc = ensure_parent_directory(target_path);
    if (rc != ERR_OK) {
        return rc;
    }

    char tmp_path[MAX_PATH_LENGTH];
    const char *suffix = (tmp_suffix && *tmp_suffix) ? tmp_suffix : ".tmp";
    snprintf(tmp_path, sizeof(tmp_path), "%s%s", target_path, suffix);

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        logger_log(LOG_ERROR, "Failed to open persistence temp file %s: %s", tmp_path, strerror(errno));
        return ERR_INTERNAL_ERROR;
    }

    rc = write_cb(fp, ctx);
    if (rc == ERR_OK && fflush(fp) == 0) {
        int fd = fileno(fp);
        if (fd >= 0 && fsync(fd) != 0) {
            rc = ERR_INTERNAL_ERROR;
        }
    } else if (rc == ERR_OK) {
        rc = ERR_INTERNAL_ERROR;
    }

    if (fclose(fp) != 0) {
        rc = ERR_INTERNAL_ERROR;
    }

    if (rc != ERR_OK) {
        unlink(tmp_path);
        return rc;
    }

    if (rename(tmp_path, target_path) != 0) {
        logger_log(LOG_ERROR, "Failed to replace %s with temp file %s: %s", target_path, tmp_path, strerror(errno));
        unlink(tmp_path);
        return ERR_INTERNAL_ERROR;
    }

    return ERR_OK;
}
