#ifndef HASHMAP_H
#define HASHMAP_H

#include "basic.h"

// Forward declarations
typedef struct HashMap HashMap;
typedef struct HashMapIterator HashMapIterator;

// HashMap operations
HashMap *hashmap_create(size_t initial_capacity);
void hashmap_destroy(HashMap *map);
int hashmap_put(HashMap *map, const char *key, void *value);
void *hashmap_get(HashMap *map, const char *key);
int hashmap_remove(HashMap *map, const char *key);
size_t hashmap_size(HashMap *map);

// HashMap iteration
HashMapIterator *hashmap_iterator(HashMap *map);
int hashmap_iterator_has_next(HashMapIterator *iter);
void *hashmap_iterator_next(HashMapIterator *iter, char **key);
void hashmap_iterator_destroy(HashMapIterator *iter);

#endif // HASHMAP_H
