#ifndef PERSISTENCE_H
#define PERSISTENCE_H

#include "basic.h"
#include "error.h"

typedef int (*PersistenceWriteCallback)(FILE *fp, void *ctx);

int persistence_mkdir_p(const char *path);
int persistence_atomic_write(const char *target_path,
							 const char *tmp_suffix,
							 PersistenceWriteCallback write_cb,
							 void *ctx);

#endif // PERSISTENCE_H