// handles file and metadata persistence - saving/loading from disk for restart recovery

#include "ss_persistence.h"
#include "ss_logger.h"
#include "../../include/basic.h"
#include "../../include/error.h"
#include "../../include/persistence.h"

#include <dirent.h>

typedef struct {
	char source_path[MAX_PATH_LENGTH];
} FileCopyContext;

static char storage_root[MAX_PATH_LENGTH] = {0};
static char backup_root[MAX_PATH_LENGTH] = {0};

static void normalize_directory(char *path) {
	size_t len = strlen(path);
	while (len > 1 && path[len - 1] == '/') {
		path[len - 1] = '\0';
		len--;
	}
}

static void derive_backup_root(const char *storage_path) {
	char root[MAX_PATH_LENGTH];
	SAFE_STRNCPY(root, storage_path, sizeof(root));
	normalize_directory(root);

	char *slash = strrchr(root, '/');
	if (slash && slash != root) {
		*slash = '\0';
	} else if (slash == root) {
		*(slash + 1) = '\0';
	} else {
		SAFE_STRNCPY(root, ".", sizeof(root));
	}

	snprintf(backup_root, sizeof(backup_root), "%s/metadata/backups", root);
}

static int file_copy_callback(FILE *fp, void *ctx) {
	FileCopyContext *copy_ctx = (FileCopyContext *)ctx;
	FILE *src = fopen(copy_ctx->source_path, "rb");
	if (!src) {
		ss_log_warning("Persistence", "Source missing: %s", copy_ctx->source_path);
		return ERR_FILE_NOT_FOUND;
	}

	char buffer[8192];
	size_t read_bytes;
	while ((read_bytes = fread(buffer, 1, sizeof(buffer), src)) > 0) {
		if (fwrite(buffer, 1, read_bytes, fp) != read_bytes) {
			fclose(src);
			return ERR_INTERNAL_ERROR;
		}
	}

	int rc = ferror(src) ? ERR_INTERNAL_ERROR : ERR_OK;
	fclose(src);
	return rc;
}

static int copy_file_atomic(const char *source, const char *dest) {
	FileCopyContext ctx;
	SAFE_STRNCPY(ctx.source_path, source, sizeof(ctx.source_path));
	return persistence_atomic_write(dest, ".tmp", file_copy_callback, &ctx);
}

static void backup_path_for(const char *filename, char *out, size_t len) {
	snprintf(out, len, "%s/%s.bak", backup_root, filename);
}

static void storage_path_for(const char *filename, char *out, size_t len) {
	snprintf(out, len, "%s/%s", storage_root, filename);
}

static int restore_backups_recursive(const char *dir_path, const char *relative) {
	DIR *dir = opendir(dir_path);
	if (!dir) {
		if (errno == ENOENT) {
			return ERR_OK;
		}
		ss_log_warning("Persistence", "Failed to open %s: %s", dir_path, strerror(errno));
		return ERR_INTERNAL_ERROR;
	}

	struct dirent *entry;
	while ((entry = readdir(dir))) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
			continue;
		}

		char child_path[MAX_PATH_LENGTH];
		snprintf(child_path, sizeof(child_path), "%s/%s", dir_path, entry->d_name);

		struct stat st;
		if (stat(child_path, &st) != 0) {
			continue;
		}

		if (S_ISDIR(st.st_mode)) {
			char next_relative[MAX_PATH_LENGTH];
			if (relative && *relative) {
				snprintf(next_relative, sizeof(next_relative), "%s/%s", relative, entry->d_name);
			} else {
				SAFE_STRNCPY(next_relative, entry->d_name, sizeof(next_relative));
			}

			int rc = restore_backups_recursive(child_path, next_relative);
			if (rc != ERR_OK) {
				closedir(dir);
				return rc;
			}
			continue;
		}

		size_t name_len = strlen(entry->d_name);
		if (name_len < 5 || strcmp(entry->d_name + name_len - 4, ".bak") != 0) {
			continue;
		}

		char rel_path[MAX_PATH_LENGTH];
		if (relative && *relative) {
			snprintf(rel_path, sizeof(rel_path), "%s/%s", relative, entry->d_name);
		} else {
			SAFE_STRNCPY(rel_path, entry->d_name, sizeof(rel_path));
		}

		rel_path[strlen(rel_path) - 4] = '\0';

		char target_path[MAX_PATH_LENGTH];
		storage_path_for(rel_path, target_path, sizeof(target_path));
		if (access(target_path, F_OK) == 0) {
			continue;
		}

		ss_log_info("Persistence", "Restoring %s from backup", rel_path);
		int rc = copy_file_atomic(child_path, target_path);
		if (rc != ERR_OK) {
			closedir(dir);
			return rc;
		}
	}

	closedir(dir);
	return ERR_OK;
}

int ss_persistence_init(const char *storage_path) {
	if (!storage_path || !*storage_path) {
		return ERR_INVALID_REQUEST;
	}

	SAFE_STRNCPY(storage_root, storage_path, sizeof(storage_root));
	normalize_directory(storage_root);
	derive_backup_root(storage_root);

	int rc = persistence_mkdir_p(backup_root);
	if (rc != ERR_OK) {
		ss_log_warning("Persistence", "Failed to create backup dir %s", backup_root);
		return rc;
	}

	rc = ss_persistence_restore_backups();
	if (rc == ERR_OK) {
		ss_log_info("Persistence", "Storage backups initialized under %s", backup_root);
	}
	return rc;
}

int ss_persistence_restore_backups(void) {
	return restore_backups_recursive(backup_root, "");
}

int ss_persistence_snapshot_file(const char *filename) {
	if (!filename || !*filename) {
		return ERR_INVALID_REQUEST;
	}

	char source[MAX_PATH_LENGTH];
	storage_path_for(filename, source, sizeof(source));
	if (access(source, F_OK) != 0) {
		return ERR_FILE_NOT_FOUND;
	}

	char backup[MAX_PATH_LENGTH];
	backup_path_for(filename, backup, sizeof(backup));
	int rc = copy_file_atomic(source, backup);
	if (rc != ERR_OK) {
		ss_log_warning("Persistence", "Failed to snapshot %s (err=%d)", filename, rc);
	}
	return rc;
}

int ss_persistence_remove_backup(const char *filename) {
	if (!filename || !*filename) {
		return ERR_INVALID_REQUEST;
	}

	char backup[MAX_PATH_LENGTH];
	backup_path_for(filename, backup, sizeof(backup));
	if (unlink(backup) != 0 && errno != ENOENT) {
		ss_log_warning("Persistence", "Failed to remove backup %s: %s", filename, strerror(errno));
		return ERR_INTERNAL_ERROR;
	}
	return ERR_OK;
}