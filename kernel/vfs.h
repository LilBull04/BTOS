#pragma once
#include "kernel.h"

#define VFS_MAX 1024
typedef struct {
    char name[128];      /* chemin absolu, ex. "/Programmes/bonjour.exe" */
    uint8_t *data;
    uint32_t size;
    bool is_dir;
    bool owned;          /* data alloué par kmalloc (sinon : pointe dans l'archive TAR) */
} vfs_file_t;

void vfs_init(const uint8_t *tar, size_t len);
int vfs_count(void);
vfs_file_t *vfs_get(int i);
vfs_file_t *vfs_find(const char *path);
vfs_file_t *vfs_write(const char *path, const void *data, uint32_t size);
bool vfs_in_dir(const char *path, const char *dir);
const char *vfs_basename(const char *path);
int  vfs_remove(const char *path);
bool vfs_mkdir(const char *path);

/* enregistrement sur disque (install.c) : chaque modification est aussi faite sur le disque */
typedef struct {
    bool (*write)(const char *path, const void *data, uint32_t size);
    bool (*remove)(const char *path);
    bool (*mkdir)(const char *path);
} vfs_store_t;
void vfs_set_store(const vfs_store_t *s);
