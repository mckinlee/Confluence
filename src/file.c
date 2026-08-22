#include "confluence/file.h"

#include <errno.h>
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <direct.h>

#define CONFLUENCE_FILE_WINDOWS_IMPLEMENTATION
#include "file_windows.h"

FILE* confluence_file_open(const char* path, const char* mode) {
    if (path == NULL || mode == NULL) {
        confluence_set_path_error(ERROR_INVALID_PARAMETER, EINVAL);
        return NULL;
    }
    ConfluenceWindowsErrorState incoming_error = confluence_capture_windows_error_state();
    wchar_t* wide_path = confluence_prepare_utf8_windows_path(path, CONFLUENCE_WINDOWS_FILE_PATH);
    if (wide_path == NULL) {
        return NULL;
    }
    wchar_t* wide_mode = confluence_utf8_to_wide(mode);
    if (wide_mode == NULL) {
        ConfluenceWindowsErrorState error = confluence_capture_windows_error_state();
        free(wide_path);
        confluence_restore_windows_error_state(error);
        return NULL;
    }

    confluence_restore_windows_error_state(incoming_error);
    FILE* file = _wfopen(wide_path, wide_mode);
    ConfluenceWindowsErrorState result_error = confluence_capture_windows_error_state();
    free(wide_mode);
    free(wide_path);
    confluence_restore_windows_error_state(result_error);
    return file;
}

int confluence_directory_create(const char* path) {
    ConfluenceWindowsErrorState incoming_error = confluence_capture_windows_error_state();
    wchar_t* wide_path = confluence_prepare_utf8_windows_path(path, CONFLUENCE_WINDOWS_DIRECTORY_PATH);
    if (wide_path == NULL) {
        return -1;
    }
    confluence_restore_windows_error_state(incoming_error);
    int result = _wmkdir(wide_path);
    ConfluenceWindowsErrorState result_error = confluence_capture_windows_error_state();
    free(wide_path);
    confluence_restore_windows_error_state(result_error);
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
