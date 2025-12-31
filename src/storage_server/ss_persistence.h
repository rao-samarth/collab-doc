#ifndef SS_PERSISTENCE_H
#define SS_PERSISTENCE_H

#include <stddef.h>

int ss_persistence_init(const char *storage_path);
int ss_persistence_restore_backups(void);
int ss_persistence_snapshot_file(const char *filename);
int ss_persistence_remove_backup(const char *filename);

#endif // SS_PERSISTENCE_H
