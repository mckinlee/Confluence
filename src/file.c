#include "confluence/file.h"

#include <errno.h>
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <direct.h>
#include <windows.h>

static wchar_t* utf8_to_wide(const char* value) {
    if (value == NULL) {
        errno = EINVAL;
        return NULL;
    }

    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, NULL, 0);
    if (length == 0) {
        errno = EINVAL;
        return NULL;
    }

    wchar_t* wide = malloc((size_t)length * sizeof(wchar_t));
    if (wide == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, wide, length) == 0) {
        free(wide);
        errno = EINVAL;
        return NULL;
    }
    return wide;
}

FILE* confluence_file_open(const char* path, const char* mode) {
    wchar_t* wide_path = utf8_to_wide(path);
    if (wide_path == NULL) {
        return NULL;
    }
    wchar_t* wide_mode = utf8_to_wide(mode);
    if (wide_mode == NULL) {
        free(wide_path);
        return NULL;
    }

    FILE* file = _wfopen(wide_path, wide_mode);
    free(wide_mode);
    free(wide_path);
    return file;
}

int confluence_directory_create(const char* path) {
    wchar_t* wide_path = utf8_to_wide(path);
    if (wide_path == NULL) {
        return -1;
    }
    int result = _wmkdir(wide_path);
    free(wide_path);
    return result;
}
#else
#include <sys/stat.h>

FILE* confluence_file_open(const char* path, const char* mode) {
    return fopen(path, mode);
}

int confluence_directory_create(const char* path) {
    return mkdir(path, 0755);
}
#endif
