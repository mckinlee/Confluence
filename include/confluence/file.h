#ifndef CONFLUENCE_FILE_H
#define CONFLUENCE_FILE_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// Filesystem path arguments use UTF-8 on every platform.
FILE* confluence_file_open(const char* path, const char* mode);
int confluence_directory_create(const char* path);

#ifdef __cplusplus
}
#endif

#endif /* CONFLUENCE_FILE_H */
