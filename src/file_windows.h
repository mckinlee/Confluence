#ifndef CONFLUENCE_FILE_WINDOWS_H
#define CONFLUENCE_FILE_WINDOWS_H

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include <windows.h>

typedef enum ConfluenceWindowsPathOperation {
    CONFLUENCE_WINDOWS_FILE_PATH,
    CONFLUENCE_WINDOWS_DIRECTORY_PATH,
} ConfluenceWindowsPathOperation;

enum {
    CONFLUENCE_WINDOWS_PATH_CAPACITY = 32768,
};

/* Noninstalled observation seam; intentionally absent from Windows DLL exports. */
#define CONFLUENCE_WINDOWS_INTERNAL

CONFLUENCE_WINDOWS_INTERNAL wchar_t* confluence_utf8_to_wide(const char* value);
CONFLUENCE_WINDOWS_INTERNAL wchar_t*
confluence_prepare_wide_windows_path(const wchar_t* path, ConfluenceWindowsPathOperation operation,
                                     const wchar_t* base_override);

#ifdef CONFLUENCE_FILE_WINDOWS_IMPLEMENTATION

typedef struct ConfluenceWindowsErrorState {
    DWORD windows_error;
    unsigned long dos_error;
    int c_error;
} ConfluenceWindowsErrorState;

enum {
    CONFLUENCE_WINDOWS_MAX_UTF8_BYTES = 3 * (CONFLUENCE_WINDOWS_PATH_CAPACITY - 1),
};

static ConfluenceWindowsErrorState confluence_capture_windows_error_state(void) {
    ConfluenceWindowsErrorState state;
    state.windows_error = GetLastError();
    state.c_error = errno;
    state.dos_error = 0;
    (void)_get_doserrno(&state.dos_error);
    return state;
}

static void confluence_restore_windows_error_state(ConfluenceWindowsErrorState state) {
    (void)_set_doserrno(state.dos_error);
    errno = state.c_error;
    SetLastError(state.windows_error);
}

static void confluence_set_path_error(DWORD windows_error, int c_error) {
    (void)_set_doserrno((unsigned long)windows_error);
    errno = c_error;
    SetLastError(windows_error);
}

static void confluence_set_windows_path_error(DWORD error) {
    if (error == ERROR_NOT_ENOUGH_MEMORY || error == ERROR_OUTOFMEMORY) {
        confluence_set_path_error(error, ENOMEM);
    } else if (error == ERROR_FILENAME_EXCED_RANGE || error == ERROR_INSUFFICIENT_BUFFER ||
               error == ERROR_BUFFER_OVERFLOW) {
        confluence_set_path_error(error, ENAMETOOLONG);
    } else {
        confluence_set_path_error(error == ERROR_SUCCESS ? ERROR_INVALID_NAME : error, EINVAL);
    }
}

static void confluence_free_preserving_error(void* value) {
    ConfluenceWindowsErrorState error = confluence_capture_windows_error_state();
    free(value);
    confluence_restore_windows_error_state(error);
}

static int confluence_measure_wide_path(const wchar_t* value, size_t* length) {
    if (value == NULL) {
        confluence_set_path_error(ERROR_INVALID_PARAMETER, EINVAL);
        return 0;
    }
    for (size_t index = 0; index < CONFLUENCE_WINDOWS_PATH_CAPACITY; index++) {
        if (value[index] == L'\0') {
            *length = index;
            return 1;
        }
    }
    confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
    return 0;
}

static int confluence_checked_add(size_t first, size_t second, size_t* result) {
    if (first > SIZE_MAX - second) {
        confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
        return 0;
    }
    *result = first + second;
    return 1;
}

static void* confluence_checked_path_allocation(size_t count, size_t element_size) {
    if (count > SIZE_MAX / element_size) {
        confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
        return NULL;
    }
    void* result = malloc(count * element_size);
    if (result == NULL) {
        confluence_set_path_error(ERROR_NOT_ENOUGH_MEMORY, ENOMEM);
    }
    return result;
}

static wchar_t* confluence_duplicate_wide_path(const wchar_t* value) {
    size_t length = 0;
    if (!confluence_measure_wide_path(value, &length)) {
        return NULL;
    }
    wchar_t* duplicate = confluence_checked_path_allocation(length + 1, sizeof(wchar_t));
    if (duplicate != NULL) {
        memcpy(duplicate, value, (length + 1) * sizeof(wchar_t));
    }
    return duplicate;
}

CONFLUENCE_WINDOWS_INTERNAL wchar_t* confluence_utf8_to_wide(const char* value) {
    if (value == NULL) {
        confluence_set_path_error(ERROR_INVALID_PARAMETER, EINVAL);
        return NULL;
    }

    size_t byte_length = 0;
    while (byte_length <= CONFLUENCE_WINDOWS_MAX_UTF8_BYTES && value[byte_length] != '\0') {
        byte_length++;
    }
    if (byte_length > CONFLUENCE_WINDOWS_MAX_UTF8_BYTES) {
        confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
        return NULL;
    }

    size_t wide_capacity = byte_length + 1;
    wchar_t* wide = confluence_checked_path_allocation(wide_capacity, sizeof(wchar_t));
    if (wide == NULL) {
        return NULL;
    }
    int converted = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, wide, (int)wide_capacity);
    if (converted == 0) {
        DWORD error = GetLastError();
        free(wide);
        if (error == ERROR_INSUFFICIENT_BUFFER) {
            confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
        } else {
            confluence_set_path_error(ERROR_NO_UNICODE_TRANSLATION, EINVAL);
        }
        return NULL;
    }
    if (converted > CONFLUENCE_WINDOWS_PATH_CAPACITY) {
        free(wide);
        confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
        return NULL;
    }
    return wide;
}

static int confluence_is_path_separator(wchar_t value) {
    return value == L'\\' || value == L'/';
}

static int confluence_is_qualified_device_path(const wchar_t* path, size_t length) {
    return length >= 4 && path[0] == L'\\' && path[1] == L'\\' &&
           (path[2] == L'?' || path[2] == L'.') && path[3] == L'\\';
}

static int confluence_is_drive_letter(wchar_t value) {
    return (value >= L'A' && value <= L'Z') || (value >= L'a' && value <= L'z');
}

static wchar_t confluence_fold_ascii(wchar_t value) {
    return value >= L'A' && value <= L'Z' ? value + (L'a' - L'A') : value;
}

static int confluence_component_equals_ascii(const wchar_t* component, size_t length, const wchar_t* expected) {
    size_t expected_length = wcslen(expected);
    if (length != expected_length) {
        return 0;
    }
    for (size_t index = 0; index < length; index++) {
        if (confluence_fold_ascii(component[index]) != confluence_fold_ascii(expected[index])) {
            return 0;
        }
    }
    return 1;
}

static int confluence_is_reserved_device_component(const wchar_t* component, size_t length) {
    size_t stem_length = 0;
    while (stem_length < length && component[stem_length] != L'.' && component[stem_length] != L':') {
        stem_length++;
    }
    while (stem_length > 0 && component[stem_length - 1] == L' ') {
        stem_length--;
    }

    if (confluence_component_equals_ascii(component, stem_length, L"CON") ||
        confluence_component_equals_ascii(component, stem_length, L"PRN") ||
        confluence_component_equals_ascii(component, stem_length, L"AUX") ||
        confluence_component_equals_ascii(component, stem_length, L"NUL") ||
        confluence_component_equals_ascii(component, stem_length, L"CONIN$") ||
        confluence_component_equals_ascii(component, stem_length, L"CONOUT$")) {
        return 1;
    }

    if (stem_length == 4 && component[3] >= L'1' && component[3] <= L'9') {
        return confluence_component_equals_ascii(component, 3, L"COM") ||
               confluence_component_equals_ascii(component, 3, L"LPT");
    }
    if (stem_length == 4 &&
        (component[3] == L'\x00B9' || component[3] == L'\x00B2' || component[3] == L'\x00B3')) {
        return confluence_component_equals_ascii(component, 3, L"COM") ||
               confluence_component_equals_ascii(component, 3, L"LPT");
    }
    return 0;
}

static size_t confluence_windows_root_length(const wchar_t* path, size_t length) {
    if (length >= 3 && confluence_is_drive_letter(path[0]) && path[1] == L':' &&
        confluence_is_path_separator(path[2])) {
        return 3;
    }
    if (length >= 5 && confluence_is_path_separator(path[0]) && confluence_is_path_separator(path[1])) {
        size_t cursor = 2;
        while (cursor < length && confluence_is_path_separator(path[cursor])) {
            cursor++;
        }
        size_t server_start = cursor;
        while (cursor < length && !confluence_is_path_separator(path[cursor])) {
            cursor++;
        }
        if (cursor == server_start || cursor == length) {
            return 0;
        }
        while (cursor < length && confluence_is_path_separator(path[cursor])) {
            cursor++;
        }
        size_t share_start = cursor;
        while (cursor < length && !confluence_is_path_separator(path[cursor])) {
            cursor++;
        }
        return cursor == share_start ? 0 : cursor;
    }
    return 0;
}

static wchar_t* confluence_capture_windows_base(wchar_t drive_letter) {
    /*
     * Windows current-directory state is process-global. One fixed-capacity
     * snapshot anchors this operation; concurrent external SetCurrentDirectory
     * calls remain unsupported by the platform contract.
     */
    wchar_t* buffer = confluence_checked_path_allocation(CONFLUENCE_WINDOWS_PATH_CAPACITY, sizeof(wchar_t));
    if (buffer == NULL) {
        return NULL;
    }

    DWORD length;
    if (drive_letter == L'\0') {
        length = GetCurrentDirectoryW(CONFLUENCE_WINDOWS_PATH_CAPACITY, buffer);
    } else {
        wchar_t drive[3] = {drive_letter, L':', L'\0'};
        length = GetFullPathNameW(drive, CONFLUENCE_WINDOWS_PATH_CAPACITY, buffer, NULL);
    }
    if (length == 0) {
        DWORD error = GetLastError();
        free(buffer);
        confluence_set_windows_path_error(error);
        return NULL;
    }
    if (length >= CONFLUENCE_WINDOWS_PATH_CAPACITY) {
        free(buffer);
        confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
        return NULL;
    }
    return buffer;
}

static wchar_t* confluence_combine_windows_path(const wchar_t* path, size_t path_length,
                                                 const wchar_t* base_override, size_t* result_length) {
    int is_unc = path_length >= 2 && confluence_is_path_separator(path[0]) &&
                 confluence_is_path_separator(path[1]);
    int is_drive_absolute = path_length >= 3 && confluence_is_drive_letter(path[0]) && path[1] == L':' &&
                            confluence_is_path_separator(path[2]);
    if (is_unc || is_drive_absolute) {
        *result_length = path_length;
        return confluence_duplicate_wide_path(path);
    }

    int is_drive_relative = path_length >= 2 && confluence_is_drive_letter(path[0]) && path[1] == L':';
    int is_rooted = path_length >= 1 && confluence_is_path_separator(path[0]);
    wchar_t* captured_base = NULL;
    const wchar_t* base = base_override;
    if (base == NULL) {
        captured_base = confluence_capture_windows_base(is_drive_relative ? path[0] : L'\0');
        if (captured_base == NULL) {
            return NULL;
        }
        base = captured_base;
    }

    size_t base_length = 0;
    if (!confluence_measure_wide_path(base, &base_length)) {
        confluence_free_preserving_error(captured_base);
        return NULL;
    }
    size_t base_root_length = confluence_windows_root_length(base, base_length);
    if (base_root_length == 0 ||
        (is_drive_relative &&
         (!confluence_is_drive_letter(base[0]) || confluence_fold_ascii(base[0]) != confluence_fold_ascii(path[0])))) {
        free(captured_base);
        confluence_set_path_error(ERROR_INVALID_NAME, EINVAL);
        return NULL;
    }

    const wchar_t* suffix = path;
    size_t suffix_length = path_length;
    size_t prefix_length = base_length;
    if (is_drive_relative) {
        suffix += 2;
        suffix_length -= 2;
    } else if (is_rooted) {
        while (suffix_length > 0 && confluence_is_path_separator(*suffix)) {
            suffix++;
            suffix_length--;
        }
        prefix_length = base_root_length;
    }

    int needs_separator = suffix_length > 0 && prefix_length > 0 &&
                          !confluence_is_path_separator(base[prefix_length - 1]);
    size_t combined_length = 0;
    if (!confluence_checked_add(prefix_length, needs_separator ? 1U : 0U, &combined_length) ||
        !confluence_checked_add(combined_length, suffix_length, &combined_length)) {
        confluence_free_preserving_error(captured_base);
        return NULL;
    }
    size_t combined_capacity = 0;
    if (!confluence_checked_add(combined_length, 1, &combined_capacity)) {
        confluence_free_preserving_error(captured_base);
        return NULL;
    }
    wchar_t* combined = confluence_checked_path_allocation(combined_capacity, sizeof(wchar_t));
    if (combined == NULL) {
        confluence_free_preserving_error(captured_base);
        return NULL;
    }
    memcpy(combined, base, prefix_length * sizeof(wchar_t));
    size_t cursor = prefix_length;
    if (needs_separator) {
        combined[cursor++] = L'\\';
    }
    memcpy(combined + cursor, suffix, suffix_length * sizeof(wchar_t));
    combined[combined_length] = L'\0';
    free(captured_base);
    *result_length = combined_length;
    return combined;
}

static size_t confluence_normalized_component_length(const wchar_t* component, size_t length,
                                                      int is_final_component) {
    if (is_final_component) {
        while (length > 0 && (component[length - 1] == L' ' || component[length - 1] == L'.')) {
            length--;
        }
    } else if (length > 0 && component[length - 1] == L'.' &&
               (length == 1 || component[length - 2] != L'.')) {
        /* Ordinary Win32 normalization removes one trailing period, not a run. */
        length--;
    }
    return length;
}

static wchar_t* confluence_normalize_absolute_windows_path(const wchar_t* path, size_t input_length,
                                                           int* has_reserved_device) {
    size_t output_capacity = 0;
    size_t component_capacity = 0;
    if (!confluence_checked_add(input_length, 2, &output_capacity) ||
        !confluence_checked_add(input_length, 1, &component_capacity)) {
        return NULL;
    }
    wchar_t* output = confluence_checked_path_allocation(output_capacity, sizeof(wchar_t));
    if (output == NULL) {
        return NULL;
    }
    size_t* component_starts = confluence_checked_path_allocation(component_capacity, sizeof(size_t));
    if (component_starts == NULL) {
        confluence_free_preserving_error(output);
        return NULL;
    }
    size_t* component_lengths = confluence_checked_path_allocation(component_capacity, sizeof(size_t));
    if (component_lengths == NULL) {
        ConfluenceWindowsErrorState error = confluence_capture_windows_error_state();
        free(component_starts);
        free(output);
        confluence_restore_windows_error_state(error);
        return NULL;
    }

    size_t component_count = 0;
    size_t read = 0;
    int is_unc = 0;
    size_t server_start = 0;
    size_t server_length = 0;
    size_t share_start = 0;
    size_t share_length = 0;
    if (input_length >= 3 && confluence_is_drive_letter(path[0]) && path[1] == L':' &&
        confluence_is_path_separator(path[2])) {
        read = 3;
    } else if (input_length >= 5 && confluence_is_path_separator(path[0]) &&
               confluence_is_path_separator(path[1])) {
        is_unc = 1;
        read = 2;
        while (read < input_length && confluence_is_path_separator(path[read])) {
            read++;
        }
        server_start = read;
        while (read < input_length && !confluence_is_path_separator(path[read])) {
            read++;
        }
        server_length = read - server_start;
        while (read < input_length && confluence_is_path_separator(path[read])) {
            read++;
        }
        share_start = read;
        while (read < input_length && !confluence_is_path_separator(path[read])) {
            read++;
        }
        share_length = read - share_start;
        if (server_length == 0 || share_length == 0) {
            free(component_lengths);
            free(component_starts);
            free(output);
            confluence_set_path_error(ERROR_INVALID_NAME, EINVAL);
            return NULL;
        }
    } else {
        free(component_lengths);
        free(component_starts);
        free(output);
        confluence_set_path_error(ERROR_INVALID_NAME, EINVAL);
        return NULL;
    }

    int had_trailing_separator = input_length > 0 && confluence_is_path_separator(path[input_length - 1]);

    while (read < input_length) {
        while (read < input_length && confluence_is_path_separator(path[read])) {
            read++;
        }
        if (read == input_length) {
            break;
        }
        size_t component_start = read;
        while (read < input_length && !confluence_is_path_separator(path[read])) {
            read++;
        }
        size_t component_length = read - component_start;
        if (component_length == 1 && path[component_start] == L'.') {
            continue;
        }
        if (component_length == 2 && path[component_start] == L'.' && path[component_start + 1] == L'.') {
            if (component_count > 0) {
                component_count--;
            }
            continue;
        }
        component_starts[component_count] = component_start;
        component_lengths[component_count++] = component_length;
    }

    size_t write = 0;
    if (!is_unc) {
        output[write++] = path[0];
        output[write++] = L':';
        output[write++] = L'\\';
    } else {
        size_t normalized_share_length = share_length;
        if (component_count == 0 && !had_trailing_separator) {
            normalized_share_length = confluence_normalized_component_length(path + share_start, share_length, 1);
        }
        if (normalized_share_length == 0) {
            free(component_lengths);
            free(component_starts);
            free(output);
            confluence_set_path_error(ERROR_INVALID_NAME, EINVAL);
            return NULL;
        }
        output[write++] = L'\\';
        output[write++] = L'\\';
        memcpy(output + write, path + server_start, server_length * sizeof(wchar_t));
        write += server_length;
        output[write++] = L'\\';
        memcpy(output + write, path + share_start, normalized_share_length * sizeof(wchar_t));
        write += normalized_share_length;
    }

    *has_reserved_device = 0;
    for (size_t index = 0; index < component_count; index++) {
        int is_final_component = !had_trailing_separator && index + 1 == component_count;
        size_t normalized_length = confluence_normalized_component_length(
            path + component_starts[index], component_lengths[index], is_final_component);
        if (write > 0 && output[write - 1] != L'\\') {
            output[write++] = L'\\';
        }
        if (normalized_length > 0) {
            if (confluence_is_reserved_device_component(path + component_starts[index], normalized_length)) {
                *has_reserved_device = 1;
            }
            memcpy(output + write, path + component_starts[index], normalized_length * sizeof(wchar_t));
            write += normalized_length;
        }
    }
    if (had_trailing_separator && write > 0 && output[write - 1] != L'\\') {
        output[write++] = L'\\';
    }
    output[write] = L'\0';
    free(component_lengths);
    free(component_starts);
    return output;
}

CONFLUENCE_WINDOWS_INTERNAL wchar_t*
confluence_prepare_wide_windows_path(const wchar_t* path, ConfluenceWindowsPathOperation operation,
                                     const wchar_t* base_override) {
    size_t path_length = 0;
    if (!confluence_measure_wide_path(path, &path_length)) {
        return NULL;
    }
    if (path_length == 0 || confluence_is_qualified_device_path(path, path_length)) {
        return confluence_duplicate_wide_path(path);
    }

    size_t combined_length = 0;
    wchar_t* combined = confluence_combine_windows_path(path, path_length, base_override, &combined_length);
    if (combined == NULL) {
        return NULL;
    }
    int has_reserved_device = 0;
    wchar_t* absolute =
        confluence_normalize_absolute_windows_path(combined, combined_length, &has_reserved_device);
    if (absolute == NULL) {
        confluence_free_preserving_error(combined);
        return NULL;
    }
    free(combined);

    size_t absolute_length = 0;
    if (!confluence_measure_wide_path(absolute, &absolute_length)) {
        confluence_free_preserving_error(absolute);
        return NULL;
    }
    size_t legacy_threshold = operation == CONFLUENCE_WINDOWS_DIRECTORY_PATH ? MAX_PATH - 12U : MAX_PATH;
    if (absolute_length < legacy_threshold) {
        if (path_length < legacy_threshold) {
            free(absolute);
            return confluence_duplicate_wide_path(path);
        }
        if (has_reserved_device) {
            free(absolute);
            confluence_set_path_error(ERROR_INVALID_NAME, EINVAL);
            return NULL;
        }
        return absolute;
    }
    if (has_reserved_device) {
        free(absolute);
        confluence_set_path_error(ERROR_INVALID_NAME, EINVAL);
        return NULL;
    }

    int is_unc = absolute_length >= 2 && absolute[0] == L'\\' && absolute[1] == L'\\';
    const wchar_t* prefix = is_unc ? L"\\\\?\\UNC\\" : L"\\\\?\\";
    size_t prefix_length = is_unc ? 8U : 4U;
    size_t discarded_length = is_unc ? 2U : 0U;
    size_t extended_length = 0;
    if (!confluence_checked_add(prefix_length, absolute_length - discarded_length, &extended_length) ||
        extended_length >= CONFLUENCE_WINDOWS_PATH_CAPACITY) {
        free(absolute);
        confluence_set_path_error(ERROR_FILENAME_EXCED_RANGE, ENAMETOOLONG);
        return NULL;
    }

    wchar_t* extended = confluence_checked_path_allocation(extended_length + 1, sizeof(wchar_t));
    if (extended == NULL) {
        confluence_free_preserving_error(absolute);
        return NULL;
    }
    memcpy(extended, prefix, prefix_length * sizeof(wchar_t));
    memcpy(extended + prefix_length, absolute + discarded_length,
           (absolute_length - discarded_length + 1) * sizeof(wchar_t));
    free(absolute);
    return extended;
}

static wchar_t* confluence_prepare_utf8_windows_path(const char* path, ConfluenceWindowsPathOperation operation) {
    wchar_t* wide = confluence_utf8_to_wide(path);
    if (wide == NULL) {
        return NULL;
    }
    wchar_t* prepared = confluence_prepare_wide_windows_path(wide, operation, NULL);
    if (prepared == NULL) {
        ConfluenceWindowsErrorState error = confluence_capture_windows_error_state();
        free(wide);
        confluence_restore_windows_error_state(error);
        return NULL;
    }
    free(wide);
    return prepared;
}

#endif /* CONFLUENCE_FILE_WINDOWS_IMPLEMENTATION */

#undef CONFLUENCE_WINDOWS_INTERNAL

#endif /* CONFLUENCE_FILE_WINDOWS_H */
