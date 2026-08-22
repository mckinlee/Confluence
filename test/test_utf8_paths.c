#include "confluence/dol.h"
#include "confluence/file.h"
#include "confluence/rarc.h"
#ifdef CONFLUENCE_DOL_YAML
#include "confluence/yaml.h"
#endif

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include "../src/file_windows.h"

#include <process.h>

static wchar_t* test_join_wide(const wchar_t* first, const wchar_t* second) {
    size_t first_length = wcslen(first);
    size_t second_length = wcslen(second);
    if (first_length > SIZE_MAX - second_length - 1) {
        return NULL;
    }
    wchar_t* result = malloc((first_length + second_length + 1) * sizeof(wchar_t));
    if (result != NULL) {
        memcpy(result, first, first_length * sizeof(wchar_t));
        memcpy(result + first_length, second, (second_length + 1) * sizeof(wchar_t));
    }
    return result;
}

static wchar_t* test_extend_wide_path(const wchar_t* prefix, size_t total_length, wchar_t fill) {
    size_t prefix_length = wcslen(prefix);
    if (prefix_length > total_length || total_length >= CONFLUENCE_WINDOWS_PATH_CAPACITY) {
        return NULL;
    }
    wchar_t* result = malloc((total_length + 1) * sizeof(wchar_t));
    if (result == NULL) {
        return NULL;
    }
    memcpy(result, prefix, prefix_length * sizeof(wchar_t));
    size_t cursor = prefix_length;
    while (cursor < total_length) {
        if (cursor > 0 && result[cursor - 1] != L'\\' && total_length - cursor > 1) {
            result[cursor++] = L'\\';
        }
        size_t component_length = total_length - cursor;
        if (component_length > 16) {
            component_length = 16;
        }
        wmemset(result + cursor, fill, component_length);
        cursor += component_length;
    }
    result[total_length] = L'\0';
    return result;
}

static wchar_t* test_fill_wide_component(const wchar_t* prefix, const wchar_t* suffix,
                                         size_t total_length, wchar_t fill) {
    size_t prefix_length = wcslen(prefix);
    size_t suffix_length = wcslen(suffix);
    if (prefix_length > total_length || suffix_length > total_length - prefix_length ||
        total_length >= CONFLUENCE_WINDOWS_PATH_CAPACITY) {
        return NULL;
    }
    wchar_t* result = malloc((total_length + 1) * sizeof(wchar_t));
    if (result == NULL) {
        return NULL;
    }
    memcpy(result, prefix, prefix_length * sizeof(wchar_t));
    wmemset(result + prefix_length, fill, total_length - prefix_length - suffix_length);
    memcpy(result + total_length - suffix_length, suffix, (suffix_length + 1) * sizeof(wchar_t));
    return result;
}

static wchar_t* test_extended_path(const wchar_t* absolute) {
    int is_unc = absolute[0] == L'\\' && absolute[1] == L'\\';
    const wchar_t* prefix = is_unc ? L"\\\\?\\UNC\\" : L"\\\\?\\";
    return test_join_wide(prefix, absolute + (is_unc ? 2 : 0));
}

static int test_expect_prepared(const wchar_t* input, ConfluenceWindowsPathOperation operation,
                                const wchar_t* base, const wchar_t* expected, const char* label) {
    wchar_t* actual = confluence_prepare_wide_windows_path(input, operation, base);
    int matches = actual != NULL && wcscmp(actual, expected) == 0;
    if (!matches) {
        fprintf(stderr, "Prepared Windows path mismatch: %s\n", label);
    }
    free(actual);
    return matches;
}

static int test_expect_preparation_error(const wchar_t* input, ConfluenceWindowsPathOperation operation,
                                         const wchar_t* base, int expected_errno, DWORD expected_windows_error,
                                         const char* label) {
    errno = 0;
    (void)_set_doserrno(0);
    SetLastError(ERROR_SUCCESS);
    wchar_t* actual = confluence_prepare_wide_windows_path(input, operation, base);
    unsigned long dos_error = 0;
    (void)_get_doserrno(&dos_error);
    int matches = actual == NULL && errno == expected_errno && GetLastError() == expected_windows_error &&
                  dos_error == expected_windows_error;
    if (!matches) {
        fprintf(stderr, "Prepared Windows path error mismatch: %s\n", label);
    }
    free(actual);
    return matches;
}

static int test_expect_normalized_suffix(const wchar_t* base, const wchar_t* input_suffix,
                                         const wchar_t* expected_suffix, const char* label) {
    wchar_t* input = test_join_wide(base, input_suffix);
    wchar_t* expected_absolute = test_join_wide(base, expected_suffix);
    wchar_t* expected = expected_absolute == NULL ? NULL : test_extended_path(expected_absolute);
    if (input == NULL || expected_absolute == NULL || expected == NULL) {
        fprintf(stderr, "Could not allocate Windows normalization oracle: %s\n", label);
        free(expected);
        free(expected_absolute);
        free(input);
        return 0;
    }
    int matches = test_expect_prepared(input, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                                       expected, label);
    free(expected);
    free(expected_absolute);
    free(input);
    return matches;
}

static int test_expect_normalized_suffix_error(const wchar_t* base, const wchar_t* input_suffix,
                                               ConfluenceWindowsPathOperation operation,
                                               const char* label) {
    wchar_t* input = test_join_wide(base, input_suffix);
    if (input == NULL) {
        fprintf(stderr, "Could not allocate Windows normalization error oracle: %s\n", label);
        return 0;
    }
    int matches = test_expect_preparation_error(input, operation, L"C:\\ignored", EINVAL,
                                                ERROR_INVALID_NAME, label);
    free(input);
    return matches;
}

static wchar_t* test_collapsible_absolute_path(const wchar_t* root, size_t minimum_length) {
    static const wchar_t pair[] = L"\\segment\\..";
    static const wchar_t target[] = L"\\target";
    size_t root_length = wcslen(root);
    size_t pair_length = wcslen(pair);
    size_t target_length = wcslen(target);
    size_t pair_count = 0;
    size_t total_length = root_length + target_length;
    while (total_length < minimum_length) {
        pair_count++;
        total_length += pair_length;
    }

    wchar_t* result = malloc((total_length + 1) * sizeof(wchar_t));
    if (result == NULL) {
        return NULL;
    }
    size_t cursor = 0;
    memcpy(result + cursor, root, root_length * sizeof(wchar_t));
    cursor += root_length;
    for (size_t index = 0; index < pair_count; index++) {
        memcpy(result + cursor, pair, pair_length * sizeof(wchar_t));
        cursor += pair_length;
    }
    memcpy(result + cursor, target, (target_length + 1) * sizeof(wchar_t));
    return result;
}

static int test_windows_path_oracle(void) {
    int result = 0;
    wchar_t* drive_parent = test_extend_wide_path(L"C:\\base", 260, L'b');
    wchar_t* drive_base = drive_parent == NULL ? NULL : test_join_wide(drive_parent, L"\\current");
    wchar_t* relative_absolute = drive_base == NULL ? NULL : test_join_wide(drive_base, L"\\child");
    wchar_t* relative_expected = relative_absolute == NULL ? NULL : test_extended_path(relative_absolute);
    wchar_t* parent_child = drive_parent == NULL ? NULL : test_join_wide(drive_parent, L"\\child");
    wchar_t* parent_child_expected = parent_child == NULL ? NULL : test_extended_path(parent_child);

    wchar_t* drive_relative_base = test_extend_wide_path(L"D:\\drive-base", 260, L'd');
    wchar_t* drive_relative_absolute =
        drive_relative_base == NULL ? NULL : test_join_wide(drive_relative_base, L"\\child");
    wchar_t* drive_relative_expected =
        drive_relative_absolute == NULL ? NULL : test_extended_path(drive_relative_absolute);

    wchar_t* drive_absolute = test_extend_wide_path(L"C:\\absolute", 270, L'a');
    wchar_t* drive_absolute_expected = drive_absolute == NULL ? NULL : test_extended_path(drive_absolute);
    wchar_t* rooted = drive_absolute == NULL ? NULL : test_join_wide(L"", drive_absolute + 2);
    wchar_t* drive_root_clamp =
        drive_absolute == NULL ? NULL : test_join_wide(L"C:\\..\\..", drive_absolute + 2);
    wchar_t* drive_root_clamp_separator =
        drive_root_clamp == NULL ? NULL : test_join_wide(drive_root_clamp, L"\\");
    wchar_t* drive_absolute_with_separator =
        drive_absolute == NULL ? NULL : test_join_wide(drive_absolute, L"\\");
    wchar_t* drive_absolute_with_separator_expected =
        drive_absolute_with_separator == NULL ? NULL : test_extended_path(drive_absolute_with_separator);
    wchar_t* drive_collapsible = test_collapsible_absolute_path(L"C:", 270);
    wchar_t* forward_absolute = drive_absolute == NULL ? NULL : test_join_wide(L"", drive_absolute);
    if (forward_absolute != NULL) {
        for (wchar_t* cursor = forward_absolute; *cursor != L'\0'; cursor++) {
            if (*cursor == L'\\') {
                *cursor = L'/';
            }
        }
    }

    wchar_t* unc_absolute = test_extend_wide_path(L"\\\\server\\share\\absolute", 270, L'u');
    wchar_t* unc_expected = unc_absolute == NULL ? NULL : test_extended_path(unc_absolute);
    wchar_t* unc_base = test_extend_wide_path(L"\\\\server\\share\\base", 260, L'n');
    wchar_t* unc_relative_absolute = unc_base == NULL ? NULL : test_join_wide(unc_base, L"\\child");
    wchar_t* unc_relative_expected =
        unc_relative_absolute == NULL ? NULL : test_extended_path(unc_relative_absolute);
    size_t unc_root_length = wcslen(L"\\\\server\\share");
    wchar_t* rooted_unc =
        unc_root_length == 0 ? NULL : test_join_wide(L"", unc_absolute + unc_root_length);
    wchar_t* redundant_unc =
        unc_root_length == 0 ? NULL : test_join_wide(L"\\\\server\\\\\\share", unc_absolute + unc_root_length);
    wchar_t* single_period_unc_root =
        unc_root_length == 0 ? NULL : test_join_wide(L"\\\\server.\\share.", unc_absolute + unc_root_length);
    wchar_t* single_period_unc_expected =
        single_period_unc_root == NULL ? NULL : test_extended_path(single_period_unc_root);
    wchar_t* period_run_unc_root =
        unc_root_length == 0 ? NULL : test_join_wide(L"\\\\server..\\share...", unc_absolute + unc_root_length);
    wchar_t* period_run_unc_expected =
        period_run_unc_root == NULL ? NULL : test_extended_path(period_run_unc_root);
    wchar_t* long_unc_root = test_extend_wide_path(L"\\\\server\\", 260, L's');
    wchar_t* long_unc_root_with_separator =
        long_unc_root == NULL ? NULL : test_join_wide(long_unc_root, L"\\");
    wchar_t* long_unc_root_expected =
        long_unc_root_with_separator == NULL ? NULL : test_extended_path(long_unc_root_with_separator);
    wchar_t* unc_root_clamp =
        unc_root_length == 0 ? NULL
                             : test_join_wide(L"\\\\server\\share\\..\\..",
                                               unc_absolute + unc_root_length);
    wchar_t* unc_root_clamp_separator =
        unc_root_clamp == NULL ? NULL : test_join_wide(unc_root_clamp, L"\\");
    wchar_t* unc_absolute_with_separator =
        unc_absolute == NULL ? NULL : test_join_wide(unc_absolute, L"\\");
    wchar_t* unc_absolute_with_separator_expected =
        unc_absolute_with_separator == NULL ? NULL : test_extended_path(unc_absolute_with_separator);
    wchar_t* unc_collapsible = test_collapsible_absolute_path(L"\\\\server\\share", 270);
    wchar_t* terminal_period_share =
        test_fill_wide_component(L"\\\\server.\\", L"share.", 270, L's');
    wchar_t* trimmed_terminal_share =
        terminal_period_share == NULL ? NULL : test_join_wide(terminal_period_share, L"");
    if (trimmed_terminal_share != NULL) {
        trimmed_terminal_share[wcslen(trimmed_terminal_share) - 1] = L'\0';
    }
    wchar_t* trimmed_terminal_share_expected =
        trimmed_terminal_share == NULL ? NULL : test_extended_path(trimmed_terminal_share);
    wchar_t* period_share_with_separator =
        terminal_period_share == NULL ? NULL : test_join_wide(terminal_period_share, L"\\");
    wchar_t* period_share_with_separator_expected =
        period_share_with_separator == NULL ? NULL : test_extended_path(period_share_with_separator);
    wchar_t* period_share_with_child =
        terminal_period_share == NULL ? NULL : test_join_wide(terminal_period_share, L"\\child");
    wchar_t* period_share_with_child_expected =
        period_share_with_child == NULL ? NULL : test_extended_path(period_share_with_child);
    wchar_t* terminal_space_share =
        test_fill_wide_component(L"\\\\server \\", L"share.  ", 270, L'p');
    wchar_t* trimmed_terminal_space_share =
        terminal_space_share == NULL ? NULL : test_join_wide(terminal_space_share, L"");
    if (trimmed_terminal_space_share != NULL) {
        trimmed_terminal_space_share[wcslen(trimmed_terminal_space_share) - 3] = L'\0';
    }
    wchar_t* trimmed_terminal_space_share_expected =
        trimmed_terminal_space_share == NULL ? NULL : test_extended_path(trimmed_terminal_space_share);
    wchar_t* space_share_with_separator =
        terminal_space_share == NULL ? NULL : test_join_wide(terminal_space_share, L"\\");
    wchar_t* space_share_with_separator_expected =
        space_share_with_separator == NULL ? NULL : test_extended_path(space_share_with_separator);
    wchar_t* space_share_with_child =
        terminal_space_share == NULL ? NULL : test_join_wide(terminal_space_share, L"\\child");
    wchar_t* space_share_with_child_expected =
        space_share_with_child == NULL ? NULL : test_extended_path(space_share_with_child);
    wchar_t* empty_terminal_share =
        test_fill_wide_component(L"\\\\", L"\\. ", 270, L'e');

    if (drive_parent == NULL || drive_base == NULL || relative_absolute == NULL || relative_expected == NULL ||
        parent_child == NULL || parent_child_expected == NULL || drive_relative_base == NULL ||
        drive_relative_absolute == NULL || drive_relative_expected == NULL || drive_absolute == NULL ||
        drive_absolute_expected == NULL || rooted == NULL || drive_root_clamp == NULL ||
        drive_root_clamp_separator == NULL || drive_absolute_with_separator == NULL ||
        drive_absolute_with_separator_expected == NULL ||
        drive_collapsible == NULL ||
        forward_absolute == NULL || unc_absolute == NULL ||
        unc_expected == NULL || unc_base == NULL || unc_relative_absolute == NULL ||
        unc_relative_expected == NULL || rooted_unc == NULL || redundant_unc == NULL ||
        single_period_unc_root == NULL || single_period_unc_expected == NULL || period_run_unc_root == NULL ||
        period_run_unc_expected == NULL ||
        long_unc_root == NULL || long_unc_root_with_separator == NULL || long_unc_root_expected == NULL ||
        unc_root_clamp == NULL || unc_root_clamp_separator == NULL ||
        unc_absolute_with_separator == NULL || unc_absolute_with_separator_expected == NULL ||
        unc_collapsible == NULL || terminal_period_share == NULL ||
        trimmed_terminal_share == NULL || trimmed_terminal_share_expected == NULL ||
        period_share_with_separator == NULL || period_share_with_separator_expected == NULL ||
        period_share_with_child == NULL || period_share_with_child_expected == NULL ||
        terminal_space_share == NULL || trimmed_terminal_space_share == NULL ||
        trimmed_terminal_space_share_expected == NULL || space_share_with_separator == NULL ||
        space_share_with_separator_expected == NULL || space_share_with_child == NULL ||
        space_share_with_child_expected == NULL ||
        empty_terminal_share == NULL) {
        fprintf(stderr, "Could not allocate deterministic Windows path oracle\n");
        result = 1;
        goto cleanup;
    }

    if (!test_expect_prepared(L"child", CONFLUENCE_WINDOWS_FILE_PATH, drive_base, relative_expected,
                              "relative drive") ||
        !test_expect_prepared(L".\\child", CONFLUENCE_WINDOWS_FILE_PATH, drive_base, relative_expected,
                              "dotted relative drive") ||
        !test_expect_prepared(L"..\\child", CONFLUENCE_WINDOWS_FILE_PATH, drive_base,
                              parent_child_expected, "dotdot relative drive") ||
        !test_expect_prepared(L"D:child", CONFLUENCE_WINDOWS_FILE_PATH, drive_relative_base,
                              drive_relative_expected, "drive relative") ||
        !test_expect_prepared(drive_absolute, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              drive_absolute_expected, "drive absolute") ||
        !test_expect_prepared(rooted, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              drive_absolute_expected, "rooted drive") ||
        !test_expect_prepared(drive_root_clamp, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               drive_absolute_expected, "drive root clamp") ||
        !test_expect_prepared(drive_root_clamp_separator, CONFLUENCE_WINDOWS_DIRECTORY_PATH,
                               L"C:\\ignored", drive_absolute_with_separator_expected,
                               "drive root clamp trailing separator") ||
        !test_expect_prepared(drive_collapsible, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              L"C:\\target", "overlong drive spelling normalizes short") ||
        !test_expect_prepared(forward_absolute, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              drive_absolute_expected, "forward slash drive") ||
        !test_expect_prepared(unc_absolute, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored", unc_expected,
                              "UNC absolute") ||
        !test_expect_prepared(L"child", CONFLUENCE_WINDOWS_FILE_PATH, unc_base, unc_relative_expected,
                              "relative UNC") ||
        !test_expect_prepared(rooted_unc, CONFLUENCE_WINDOWS_FILE_PATH, unc_base, unc_expected,
                              "rooted UNC") ||
        !test_expect_prepared(redundant_unc, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               unc_expected, "redundant UNC separators") ||
        !test_expect_prepared(single_period_unc_root, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               single_period_unc_expected, "UNC root single-period preservation") ||
        !test_expect_prepared(period_run_unc_root, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              period_run_unc_expected, "UNC root period-run preservation") ||
        !test_expect_prepared(long_unc_root_with_separator, CONFLUENCE_WINDOWS_DIRECTORY_PATH,
                              L"C:\\ignored", long_unc_root_expected,
                              "UNC root trailing separator preservation") ||
        !test_expect_prepared(unc_root_clamp, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               unc_expected, "UNC root clamp") ||
        !test_expect_prepared(unc_root_clamp_separator, CONFLUENCE_WINDOWS_DIRECTORY_PATH,
                               L"C:\\ignored", unc_absolute_with_separator_expected,
                               "UNC root clamp trailing separator") ||
        !test_expect_prepared(unc_collapsible, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               L"\\\\server\\share\\target",
                               "overlong UNC spelling normalizes short") ||
        !test_expect_prepared(terminal_period_share, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               trimmed_terminal_share_expected, "terminal UNC share trim") ||
        !test_expect_prepared(period_share_with_separator, CONFLUENCE_WINDOWS_DIRECTORY_PATH,
                               L"C:\\ignored", period_share_with_separator_expected,
                               "UNC share separator preservation") ||
        !test_expect_prepared(period_share_with_child, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               period_share_with_child_expected, "nonterminal UNC share preservation") ||
        !test_expect_prepared(terminal_space_share, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                               trimmed_terminal_space_share_expected,
                               "terminal spaced UNC share trim") ||
        !test_expect_prepared(space_share_with_separator, CONFLUENCE_WINDOWS_DIRECTORY_PATH,
                               L"C:\\ignored", space_share_with_separator_expected,
                               "spaced UNC share separator preservation") ||
        !test_expect_prepared(space_share_with_child, CONFLUENCE_WINDOWS_FILE_PATH,
                               L"C:\\ignored", space_share_with_child_expected,
                               "nonterminal spaced UNC root preservation") ||
        !test_expect_preparation_error(empty_terminal_share, CONFLUENCE_WINDOWS_FILE_PATH,
                                       L"C:\\ignored", EINVAL, ERROR_INVALID_NAME,
                                       "empty terminal UNC share")) {
        result = 1;
        goto cleanup;
    }

    static const struct {
        const wchar_t* input_suffix;
        const wchar_t* expected_suffix;
        const char* drive_label;
        const char* unc_label;
    } normalization_cases[] = {
        {L"\\alpha///beta", L"\\alpha\\beta", "drive separator collapse", "UNC separator collapse"},
        {L"\\.\\child", L"\\child", "drive exact dot", "UNC exact dot"},
        {L"\\current\\..\\child", L"\\child", "drive exact dotdot", "UNC exact dotdot"},
        {L"\\base..\\.", L"\\base", "drive dot exposes final period run",
         "UNC dot exposes final period run"},
        {L"\\name \\child\\..", L"\\name", "drive dotdot exposes final space",
         "UNC dotdot exposes final space"},
        {L"\\name \\child\\..\\", L"\\name \\", "drive dotdot trailing separator space",
         "UNC dotdot trailing separator space"},
        {L"\\name.\\child\\..\\", L"\\name\\", "drive dotdot trailing separator period",
         "UNC dotdot trailing separator period"},
        {L"\\name..\\child\\..\\", L"\\name..\\", "drive dotdot trailing separator period run",
         "UNC dotdot trailing separator period run"},
        {L"\\name..\\. ", L"\\name..\\", "drive empty final component separator",
         "UNC empty final component separator"},
        {L"\\...\\child", L"\\...\\child", "drive three-period component",
         "UNC three-period component"},
        {L"\\....\\child", L"\\....\\child", "drive four-period component",
         "UNC four-period component"},
        {L"\\name.\\child", L"\\name\\child", "drive single trailing period",
         "UNC single trailing period"},
        {L"\\name..\\child", L"\\name..\\child", "drive two-period suffix",
         "UNC two-period suffix"},
        {L"\\name...\\child", L"\\name...\\child", "drive period-run suffix",
         "UNC period-run suffix"},
        {L"\\name .\\child", L"\\name \\child", "drive single period after space",
         "UNC single period after space"},
        {L"\\name...  ", L"\\name", "drive final trailing trim", "UNC final trailing trim"},
        {L"\\. ", L"\\", "drive final spaced dot trim", "UNC final spaced dot trim"},
        {L"\\.. ", L"\\", "drive final spaced dotdot trim", "UNC final spaced dotdot trim"},
        {L"\\name \\", L"\\name \\", "drive trailing-space directory",
         "UNC trailing-space directory"},
        {L"\\name.  \\", L"\\name.  \\", "drive trailing-character directory",
          "UNC trailing-character directory"},
        {L"\\name.\\", L"\\name\\", "drive terminal single-period directory",
         "UNC terminal single-period directory"},
        {L"\\...\\", L"\\...\\", "drive period-run directory",
         "UNC period-run directory"},
        {L"\\name \\child", L"\\name \\child", "drive intermediate trailing space",
         "UNC intermediate trailing space"},
        {L"\\. \\child", L"\\. \\child", "drive spaced dot component",
         "UNC spaced dot component"},
        {L"\\.. \\child", L"\\.. \\child", "drive spaced dotdot component",
         "UNC spaced dotdot component"},
        {L"\\alpha/\\//beta", L"\\alpha\\beta", "drive mixed separator collapse",
         "UNC mixed separator collapse"},
        {L"\\NUL \\..\\child", L"\\child", "drive removed reserved component",
         "UNC removed reserved component"},
        {L"\\NULx \\child", L"\\NULx \\child", "drive nondevice NUL prefix",
         "UNC nondevice NUL prefix"},
        {L"\\COM10. \\child", L"\\COM10. \\child", "drive nondevice COM prefix",
         "UNC nondevice COM prefix"},
        {L"\\... \\child", L"\\... \\child", "drive spaced periods", "UNC spaced periods"},
    };
    for (size_t index = 0; index < sizeof(normalization_cases) / sizeof(normalization_cases[0]); index++) {
        if (!test_expect_normalized_suffix(drive_base, normalization_cases[index].input_suffix,
                                           normalization_cases[index].expected_suffix,
                                           normalization_cases[index].drive_label) ||
            !test_expect_normalized_suffix(unc_base, normalization_cases[index].input_suffix,
                                           normalization_cases[index].expected_suffix,
                                           normalization_cases[index].unc_label)) {
            result = 1;
            goto cleanup;
        }
    }

    static const struct {
        const wchar_t* input_suffix;
        ConfluenceWindowsPathOperation operation;
        const char* drive_label;
        const char* unc_label;
    } reserved_cases[] = {
        {L"\\NUL \\child", CONFLUENCE_WINDOWS_FILE_PATH, "drive spaced NUL", "UNC spaced NUL"},
        {L"\\COM1. \\child", CONFLUENCE_WINDOWS_FILE_PATH, "drive spaced COM1", "UNC spaced COM1"},
        {L"\\COM1 :stream\\child", CONFLUENCE_WINDOWS_FILE_PATH, "drive spaced COM1 stream",
         "UNC spaced COM1 stream"},
        {L"\\COM1:stream\\child", CONFLUENCE_WINDOWS_FILE_PATH, "drive COM1 stream",
         "UNC COM1 stream"},
        {L"\\NUL  .txt\\child", CONFLUENCE_WINDOWS_FILE_PATH, "drive spaced NUL extension",
         "UNC spaced NUL extension"},
        {L"\\NUL \\", CONFLUENCE_WINDOWS_DIRECTORY_PATH, "drive NUL directory", "UNC NUL directory"},
        {L"\\NUL ", CONFLUENCE_WINDOWS_FILE_PATH, "drive final NUL", "UNC final NUL"},
        {L"\\COM\x00B9 \\child", CONFLUENCE_WINDOWS_FILE_PATH, "drive superscript COM",
         "UNC superscript COM"},
    };
    for (size_t index = 0; index < sizeof(reserved_cases) / sizeof(reserved_cases[0]); index++) {
        if (!test_expect_normalized_suffix_error(drive_base, reserved_cases[index].input_suffix,
                                                 reserved_cases[index].operation,
                                                 reserved_cases[index].drive_label) ||
            !test_expect_normalized_suffix_error(unc_base, reserved_cases[index].input_suffix,
                                                 reserved_cases[index].operation,
                                                 reserved_cases[index].unc_label)) {
            result = 1;
            goto cleanup;
        }
    }

    if (!test_expect_prepared(L"\\\\?\\C:\\a/./b", CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              L"\\\\?\\C:\\a/./b", "qualified drive preservation") ||
        !test_expect_prepared(L"\\\\?\\UNC\\server\\share/a", CONFLUENCE_WINDOWS_FILE_PATH,
                              L"C:\\ignored", L"\\\\?\\UNC\\server\\share/a",
                              "qualified UNC preservation") ||
        !test_expect_prepared(L"\\\\.\\NUL", CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              L"\\\\.\\NUL", "device preservation") ||
        !test_expect_prepared(L"", CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored", L"", "empty path") ||
        !test_expect_prepared(L"NUL", CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\x", L"NUL",
                              "short NUL preservation") ||
        !test_expect_prepared(L"NUL.txt", CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\x", L"NUL.txt",
                              "short NUL extension preservation") ||
        !test_expect_prepared(L"name. ", CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\x", L"name. ",
                              "short trailing characters")) {
        result = 1;
        goto cleanup;
    }
    if (!test_expect_preparation_error(NULL, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                                       EINVAL, ERROR_INVALID_PARAMETER, "null path")) {
        result = 1;
        goto cleanup;
    }

    wchar_t* unterminated = malloc((size_t)CONFLUENCE_WINDOWS_PATH_CAPACITY * sizeof(wchar_t));
    if (unterminated == NULL) {
        result = 1;
        goto cleanup;
    }
    wmemset(unterminated, L'x', CONFLUENCE_WINDOWS_PATH_CAPACITY);
    int unterminated_rejected =
        test_expect_preparation_error(unterminated, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                                      ENAMETOOLONG, ERROR_FILENAME_EXCED_RANGE, "unterminated path");
    free(unterminated);
    if (!unterminated_rejected) {
        result = 1;
        goto cleanup;
    }

    wchar_t* directory_247 = test_extend_wide_path(L"C:\\boundary", 247, L'q');
    wchar_t* directory_248 = test_extend_wide_path(L"C:\\boundary", 248, L'r');
    wchar_t* directory_248_expected = directory_248 == NULL ? NULL : test_extended_path(directory_248);
    wchar_t* file_259 = test_extend_wide_path(L"C:\\boundary", 259, L's');
    wchar_t* file_260 = test_extend_wide_path(L"C:\\boundary", 260, L't');
    wchar_t* file_260_expected = file_260 == NULL ? NULL : test_extended_path(file_260);
    if (directory_247 == NULL || directory_248 == NULL || directory_248_expected == NULL ||
        file_259 == NULL || file_260 == NULL || file_260_expected == NULL ||
        !test_expect_prepared(directory_247, CONFLUENCE_WINDOWS_DIRECTORY_PATH, L"C:\\ignored",
                              directory_247, "directory length 247") ||
        !test_expect_prepared(directory_248, CONFLUENCE_WINDOWS_DIRECTORY_PATH, L"C:\\ignored",
                              directory_248_expected, "directory length 248") ||
        !test_expect_prepared(file_259, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored", file_259,
                              "file length 259") ||
        !test_expect_prepared(file_260, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              file_260_expected, "file length 260")) {
        free(file_260_expected);
        free(file_260);
        free(file_259);
        free(directory_248_expected);
        free(directory_248);
        free(directory_247);
        result = 1;
        goto cleanup;
    }
    free(file_260_expected);
    free(file_260);
    free(file_259);
    free(directory_248_expected);
    free(directory_248);
    free(directory_247);

    wchar_t* file_trim_259_input = test_extend_wide_path(L"C:\\normalized", 260, L'f');
    wchar_t* file_trim_259_expected =
        file_trim_259_input == NULL ? NULL : test_join_wide(file_trim_259_input, L"");
    wchar_t* file_trim_260_input = test_extend_wide_path(L"C:\\normalized", 261, L'g');
    wchar_t* file_trim_260_absolute =
        file_trim_260_input == NULL ? NULL : test_join_wide(file_trim_260_input, L"");
    wchar_t* file_trim_260_expected = NULL;
    wchar_t* directory_trim_247_input = test_extend_wide_path(L"C:\\normalized", 248, L'h');
    wchar_t* directory_trim_247_expected =
        directory_trim_247_input == NULL ? NULL : test_join_wide(directory_trim_247_input, L"");
    wchar_t* directory_period_248 = test_extend_wide_path(L"C:\\normalized", 248, L'i');
    wchar_t* directory_period_248_expected = NULL;
    if (file_trim_259_input != NULL && file_trim_259_expected != NULL) {
        file_trim_259_input[259] = L'.';
        file_trim_259_expected[259] = L'\0';
    }
    if (file_trim_260_input != NULL && file_trim_260_absolute != NULL) {
        file_trim_260_input[260] = L'.';
        file_trim_260_absolute[260] = L'\0';
        file_trim_260_expected = test_extended_path(file_trim_260_absolute);
    }
    if (directory_trim_247_input != NULL && directory_trim_247_expected != NULL) {
        directory_trim_247_input[246] = L'.';
        directory_trim_247_input[247] = L'\\';
        directory_trim_247_expected[246] = L'\\';
        directory_trim_247_expected[247] = L'\0';
    }
    if (directory_period_248 != NULL) {
        directory_period_248[245] = L'.';
        directory_period_248[246] = L'.';
        directory_period_248[247] = L'\\';
        directory_period_248_expected = test_extended_path(directory_period_248);
    }
    if (file_trim_259_input == NULL || file_trim_259_expected == NULL || file_trim_260_input == NULL ||
        file_trim_260_absolute == NULL || file_trim_260_expected == NULL ||
        directory_trim_247_input == NULL || directory_trim_247_expected == NULL ||
        directory_period_248 == NULL || directory_period_248_expected == NULL ||
        !test_expect_prepared(file_trim_259_input, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              file_trim_259_expected, "file normalization to length 259") ||
        !test_expect_prepared(file_trim_260_input, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              file_trim_260_expected, "file normalization to length 260") ||
        !test_expect_prepared(directory_trim_247_input, CONFLUENCE_WINDOWS_DIRECTORY_PATH,
                              L"C:\\ignored", directory_trim_247_expected,
                              "directory normalization to length 247") ||
        !test_expect_prepared(directory_period_248, CONFLUENCE_WINDOWS_DIRECTORY_PATH,
                              L"C:\\ignored", directory_period_248_expected,
                              "directory period run remains length 248")) {
        free(directory_period_248_expected);
        free(directory_period_248);
        free(directory_trim_247_expected);
        free(directory_trim_247_input);
        free(file_trim_260_expected);
        free(file_trim_260_absolute);
        free(file_trim_260_input);
        free(file_trim_259_expected);
        free(file_trim_259_input);
        result = 1;
        goto cleanup;
    }
    free(directory_period_248_expected);
    free(directory_period_248);
    free(directory_trim_247_expected);
    free(directory_trim_247_input);
    free(file_trim_260_expected);
    free(file_trim_260_absolute);
    free(file_trim_260_input);
    free(file_trim_259_expected);
    free(file_trim_259_input);

    wchar_t* trailing_input = test_join_wide(drive_base, L"\\folder. ");
    wchar_t* trailing_absolute = test_join_wide(drive_base, L"\\folder");
    wchar_t* trailing_expected = trailing_absolute == NULL ? NULL : test_extended_path(trailing_absolute);
    wchar_t* reserved_input = test_join_wide(drive_base, L"\\NUL.txt");
    wchar_t* reserved_stream = test_join_wide(drive_base, L"\\COM1:stream");
    wchar_t* popped_reserved = test_join_wide(drive_base, L"\\NUL\\..\\child");
    if (trailing_input == NULL || trailing_absolute == NULL || trailing_expected == NULL ||
        reserved_input == NULL || reserved_stream == NULL || popped_reserved == NULL ||
        !test_expect_prepared(trailing_input, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              trailing_expected, "long trailing normalization") ||
        !test_expect_preparation_error(reserved_input, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                                       EINVAL, ERROR_INVALID_NAME, "long reserved component") ||
        !test_expect_preparation_error(reserved_stream, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                                       EINVAL, ERROR_INVALID_NAME, "long reserved stream component") ||
        !test_expect_prepared(popped_reserved, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              relative_expected, "popped reserved component")) {
        free(popped_reserved);
        free(reserved_stream);
        free(reserved_input);
        free(trailing_expected);
        free(trailing_absolute);
        free(trailing_input);
        result = 1;
        goto cleanup;
    }
    free(popped_reserved);
    free(reserved_stream);
    free(reserved_input);
    free(trailing_expected);
    free(trailing_absolute);
    free(trailing_input);

    wchar_t* maximum_absolute = test_extend_wide_path(L"C:\\maximum", 32763, L'm');
    wchar_t* maximum_expected = maximum_absolute == NULL ? NULL : test_extended_path(maximum_absolute);
    wchar_t* excessive_absolute = test_extend_wide_path(L"C:\\excessive", 32764, L'x');
    if (maximum_absolute == NULL || maximum_expected == NULL || excessive_absolute == NULL ||
        wcslen(maximum_expected) != 32767 ||
        !test_expect_prepared(maximum_absolute, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                              maximum_expected, "32767 visible prepared characters") ||
        !test_expect_preparation_error(excessive_absolute, CONFLUENCE_WINDOWS_FILE_PATH, L"C:\\ignored",
                                       ENAMETOOLONG, ERROR_FILENAME_EXCED_RANGE,
                                       "32768 visible prepared characters")) {
        free(excessive_absolute);
        free(maximum_expected);
        free(maximum_absolute);
        result = 1;
        goto cleanup;
    }
    free(excessive_absolute);
    free(maximum_expected);
    free(maximum_absolute);

    wchar_t* maximum_unc_absolute =
        test_extend_wide_path(L"\\\\server\\share\\maximum", 32761, L'u');
    wchar_t* maximum_unc_expected =
        maximum_unc_absolute == NULL ? NULL : test_extended_path(maximum_unc_absolute);
    wchar_t* excessive_unc_absolute =
        test_extend_wide_path(L"\\\\server\\share\\excessive", 32762, L'v');
    if (maximum_unc_absolute == NULL || maximum_unc_expected == NULL ||
        excessive_unc_absolute == NULL || wcslen(maximum_unc_expected) != 32767 ||
        !test_expect_prepared(maximum_unc_absolute, CONFLUENCE_WINDOWS_FILE_PATH,
                              L"C:\\ignored", maximum_unc_expected,
                              "UNC 32767 visible prepared characters") ||
        !test_expect_preparation_error(excessive_unc_absolute, CONFLUENCE_WINDOWS_FILE_PATH,
                                       L"C:\\ignored", ENAMETOOLONG,
                                       ERROR_FILENAME_EXCED_RANGE,
                                       "UNC 32768 visible prepared characters")) {
        free(excessive_unc_absolute);
        free(maximum_unc_expected);
        free(maximum_unc_absolute);
        result = 1;
        goto cleanup;
    }
    free(excessive_unc_absolute);
    free(maximum_unc_expected);
    free(maximum_unc_absolute);

    wchar_t* maximum_dotted_unc_absolute =
        test_extend_wide_path(L"\\\\server.\\share.\\maximum", 32761, L'w');
    wchar_t* maximum_dotted_unc_expected =
        maximum_dotted_unc_absolute == NULL ? NULL : test_extended_path(maximum_dotted_unc_absolute);
    wchar_t* excessive_dotted_unc_absolute =
        test_extend_wide_path(L"\\\\server.\\share.\\excessive", 32762, L'y');
    if (maximum_dotted_unc_absolute == NULL || maximum_dotted_unc_expected == NULL ||
        excessive_dotted_unc_absolute == NULL || wcslen(maximum_dotted_unc_expected) != 32767 ||
        !test_expect_prepared(maximum_dotted_unc_absolute, CONFLUENCE_WINDOWS_FILE_PATH,
                              L"C:\\ignored", maximum_dotted_unc_expected,
                              "dotted UNC 32767 visible prepared characters") ||
        !test_expect_preparation_error(excessive_dotted_unc_absolute, CONFLUENCE_WINDOWS_FILE_PATH,
                                       L"C:\\ignored", ENAMETOOLONG,
                                       ERROR_FILENAME_EXCED_RANGE,
                                       "dotted UNC 32768 visible prepared characters")) {
        free(excessive_dotted_unc_absolute);
        free(maximum_dotted_unc_expected);
        free(maximum_dotted_unc_absolute);
        result = 1;
        goto cleanup;
    }
    free(excessive_dotted_unc_absolute);
    free(maximum_dotted_unc_expected);
    free(maximum_dotted_unc_absolute);

    errno = 0;
    (void)_set_doserrno(0);
    SetLastError(ERROR_SUCCESS);
    wchar_t* invalid_utf8 = confluence_utf8_to_wide("invalid-\xC3\x28");
    unsigned long invalid_dos_error = 0;
    (void)_get_doserrno(&invalid_dos_error);
    if (invalid_utf8 != NULL || errno != EINVAL || GetLastError() != ERROR_NO_UNICODE_TRANSLATION ||
        invalid_dos_error != ERROR_NO_UNICODE_TRANSLATION) {
        free(invalid_utf8);
        fprintf(stderr, "Malformed UTF-8 did not have deterministic errors\n");
        result = 1;
        goto cleanup;
    }

    errno = 0;
    (void)_set_doserrno(0);
    SetLastError(ERROR_SUCCESS);
    FILE* invalid_arguments = confluence_file_open("invalid-\xC3\x28", NULL);
    unsigned long invalid_argument_dos_error = 0;
    (void)_get_doserrno(&invalid_argument_dos_error);
    if (invalid_arguments != NULL || errno != EINVAL || GetLastError() != ERROR_INVALID_PARAMETER ||
        invalid_argument_dos_error != ERROR_INVALID_PARAMETER) {
        if (invalid_arguments != NULL) {
            fclose(invalid_arguments);
        }
        fprintf(stderr, "Null mode did not take precedence over path preparation\n");
        result = 1;
        goto cleanup;
    }

cleanup:
    free(empty_terminal_share);
    free(space_share_with_child_expected);
    free(space_share_with_child);
    free(space_share_with_separator_expected);
    free(space_share_with_separator);
    free(trimmed_terminal_space_share_expected);
    free(trimmed_terminal_space_share);
    free(terminal_space_share);
    free(period_share_with_child_expected);
    free(period_share_with_child);
    free(period_share_with_separator_expected);
    free(period_share_with_separator);
    free(trimmed_terminal_share_expected);
    free(trimmed_terminal_share);
    free(terminal_period_share);
    free(unc_collapsible);
    free(unc_absolute_with_separator_expected);
    free(unc_absolute_with_separator);
    free(unc_root_clamp_separator);
    free(unc_root_clamp);
    free(long_unc_root_expected);
    free(long_unc_root_with_separator);
    free(long_unc_root);
    free(period_run_unc_expected);
    free(period_run_unc_root);
    free(single_period_unc_expected);
    free(single_period_unc_root);
    free(redundant_unc);
    free(rooted_unc);
    free(unc_relative_expected);
    free(unc_relative_absolute);
    free(unc_base);
    free(unc_expected);
    free(unc_absolute);
    free(forward_absolute);
    free(drive_collapsible);
    free(drive_absolute_with_separator_expected);
    free(drive_absolute_with_separator);
    free(drive_root_clamp_separator);
    free(drive_root_clamp);
    free(rooted);
    free(drive_absolute_expected);
    free(drive_absolute);
    free(drive_relative_expected);
    free(drive_relative_absolute);
    free(drive_relative_base);
    free(parent_child_expected);
    free(parent_child);
    free(relative_expected);
    free(relative_absolute);
    free(drive_base);
    free(drive_parent);
    return result;
}

static char* test_wide_to_utf8(const wchar_t* value) {
    int capacity = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, NULL, 0, NULL, NULL);
    if (capacity == 0) {
        return NULL;
    }
    char* result = malloc((size_t)capacity);
    if (result == NULL ||
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, result, capacity, NULL, NULL) == 0) {
        free(result);
        return NULL;
    }
    return result;
}

static char* test_join_utf8(const char* first, const char* second) {
    size_t first_length = strlen(first);
    size_t second_length = strlen(second);
    if (first_length > SIZE_MAX - second_length - 1) {
        return NULL;
    }
    char* result = malloc(first_length + second_length + 1);
    if (result != NULL) {
        memcpy(result, first, first_length);
        memcpy(result + first_length, second, second_length + 1);
    }
    return result;
}

static char* test_join3_utf8(const char* first, const char* second, const char* third) {
    char* prefix = test_join_utf8(first, second);
    if (prefix == NULL) {
        return NULL;
    }
    char* result = test_join_utf8(prefix, third);
    free(prefix);
    return result;
}

static char* test_extend_utf8_path(const char* prefix, size_t total_length, char fill) {
    size_t prefix_length = strlen(prefix);
    if (prefix_length >= total_length || total_length - prefix_length - 1 > 255) {
        return NULL;
    }
    char* result = malloc(total_length + 1);
    if (result == NULL) {
        return NULL;
    }
    memcpy(result, prefix, prefix_length);
    result[prefix_length] = '\\';
    memset(result + prefix_length + 1, fill, total_length - prefix_length - 1);
    result[total_length] = '\0';
    return result;
}

enum {
    TEST_MAX_CLEANUP_FILES = 16,
    TEST_MAX_CLEANUP_DIRECTORIES = 16,
};

typedef struct TestCleanupRegistry {
    wchar_t* files[TEST_MAX_CLEANUP_FILES];
    size_t file_count;
    wchar_t* directories[TEST_MAX_CLEANUP_DIRECTORIES];
    size_t directory_count;
} TestCleanupRegistry;

static wchar_t* test_prepare_cleanup_path(const char* path, ConfluenceWindowsPathOperation operation) {
    wchar_t* wide = confluence_utf8_to_wide(path);
    if (wide == NULL) {
        return NULL;
    }
    wchar_t* prepared = confluence_prepare_wide_windows_path(wide, operation, NULL);
    if (prepared == NULL) {
        DWORD windows_error = GetLastError();
        int c_error = errno;
        unsigned long dos_error = 0;
        (void)_get_doserrno(&dos_error);
        free(wide);
        (void)_set_doserrno(dos_error);
        errno = c_error;
        SetLastError(windows_error);
        return NULL;
    }
    free(wide);
    return prepared;
}

static int test_register_cleanup_path(TestCleanupRegistry* registry, const char* path,
                                      ConfluenceWindowsPathOperation operation) {
    wchar_t* prepared = test_prepare_cleanup_path(path, operation);
    if (prepared == NULL) {
        return 0;
    }
    if (operation == CONFLUENCE_WINDOWS_FILE_PATH) {
        if (registry->file_count == TEST_MAX_CLEANUP_FILES) {
            free(prepared);
            return 0;
        }
        registry->files[registry->file_count++] = prepared;
    } else {
        if (registry->directory_count == TEST_MAX_CLEANUP_DIRECTORIES) {
            free(prepared);
            return 0;
        }
        registry->directories[registry->directory_count++] = prepared;
    }
    return 1;
}

static int test_cleanup_paths(TestCleanupRegistry* registry) {
    int result = 0;
    while (registry->file_count > 0) {
        wchar_t* path = registry->files[--registry->file_count];
        if (!DeleteFileW(path)) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
                fprintf(stderr, "Could not remove a Windows test file during cleanup\n");
                result = 1;
            }
        }
        free(path);
    }
    while (registry->directory_count > 0) {
        wchar_t* path = registry->directories[--registry->directory_count];
        if (!RemoveDirectoryW(path)) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
                fprintf(stderr, "Could not remove a Windows test directory during cleanup\n");
                result = 1;
            }
        }
        free(path);
    }
    return result;
}

static char* test_create_unique_root(TestCleanupRegistry* registry) {
    wchar_t root[96];
    for (unsigned int attempt = 0; attempt < 100; attempt++) {
        int length = swprintf(root, sizeof(root) / sizeof(root[0]), L"confluence-test-%lu-%llu-%u",
                              (unsigned long)_getpid(), (unsigned long long)GetTickCount64(), attempt);
        if (length <= 0 || (size_t)length >= sizeof(root) / sizeof(root[0])) {
            return NULL;
        }
        if (CreateDirectoryW(root, NULL)) {
            char* utf8 = test_wide_to_utf8(root);
            if (utf8 == NULL ||
                !test_register_cleanup_path(registry, utf8, CONFLUENCE_WINDOWS_DIRECTORY_PATH)) {
                RemoveDirectoryW(root);
                free(utf8);
                return NULL;
            }
            return utf8;
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) {
            return NULL;
        }
    }
    return NULL;
}
#endif

#ifndef _WIN32
static int test_remove_posix_path(const char* path) {
    if (remove(path) == 0 || errno == ENOENT) {
        return 0;
    }
    fprintf(stderr, "Could not remove POSIX test path during cleanup: %s\n", path);
    return -1;
}
#endif

static void write_be16(uint8_t* output, uint16_t value) {
    output[0] = (uint8_t)(value >> 8);
    output[1] = (uint8_t)value;
}

static void write_be32(uint8_t* output, uint32_t value) {
    output[0] = (uint8_t)(value >> 24);
    output[1] = (uint8_t)(value >> 16);
    output[2] = (uint8_t)(value >> 8);
    output[3] = (uint8_t)value;
}

static int write_file(const char* path, const void* data, size_t size) {
    FILE* file = confluence_file_open(path, "wb");
    if (file == NULL) {
        return -1;
    }
    int wrote_all = fwrite(data, 1, size, file) == size;
    int close_result = fclose(file);
    return wrote_all && close_result == 0 ? 0 : -1;
}

static int file_matches(const char* path, const void* expected, size_t size) {
    FILE* file = confluence_file_open(path, "rb");
    if (file == NULL) {
        return 0;
    }
    uint8_t* actual = malloc(size);
    int matches = actual != NULL && fread(actual, 1, size, file) == size &&
                  memcmp(actual, expected, size) == 0 && fgetc(file) == EOF;
    free(actual);
    int close_result = fclose(file);
    return matches && close_result == 0;
}

static int write_minimal_rarc(const char* path) {
    enum {
        RARC_HEADER = 0,
        RARC_INFO = 0x20,
        RARC_DIRECTORY = 0x40,
        RARC_ENTRIES = 0x50,
        RARC_STRINGS = 0xA0,
        RARC_DATA = 0xB4,
        RARC_TOTAL = 0xB8,
    };
    uint8_t bytes[RARC_TOTAL] = {0};
    memcpy(bytes + RARC_HEADER, "RARC", 4);
    write_be32(bytes + RARC_HEADER + 0x04, RARC_TOTAL);
    write_be32(bytes + RARC_HEADER + 0x08, 0x20);
    write_be32(bytes + RARC_HEADER + 0x0C, RARC_DATA - 0x20);
    write_be32(bytes + RARC_HEADER + 0x10, 4);
    write_be32(bytes + RARC_HEADER + 0x14, 4);

    write_be32(bytes + RARC_INFO + 0x00, 1);
    write_be32(bytes + RARC_INFO + 0x04, RARC_DIRECTORY - RARC_INFO);
    write_be32(bytes + RARC_INFO + 0x08, 4);
    write_be32(bytes + RARC_INFO + 0x0C, RARC_ENTRIES - RARC_INFO);
    write_be32(bytes + RARC_INFO + 0x10, 0x14);
    write_be32(bytes + RARC_INFO + 0x14, RARC_STRINGS - RARC_INFO);
    write_be16(bytes + RARC_INFO + 0x18, 1);

    write_be32(bytes + RARC_DIRECTORY + 0x00, UINT32_MAX);
    write_be32(bytes + RARC_DIRECTORY + 0x04, 0x52415243);
    write_be16(bytes + RARC_DIRECTORY + 0x08, 0);
    write_be16(bytes + RARC_DIRECTORY + 0x0A, 4);
    write_be32(bytes + RARC_DIRECTORY + 0x0C, 0);

    uint8_t* entry = bytes + RARC_ENTRIES;
    write_be16(entry + 0x00, UINT16_MAX);
    write_be16(entry + 0x04, 0x0200);
    write_be16(entry + 0x06, 5);
    entry += 0x14;
    write_be16(entry + 0x00, UINT16_MAX);
    write_be16(entry + 0x04, 0x0200);
    write_be16(entry + 0x06, 7);
    write_be32(entry + 0x08, UINT32_MAX);
    entry += 0x14;
    write_be16(entry + 0x00, UINT16_MAX);
    write_be16(entry + 0x04, 0x0200);
    write_be16(entry + 0x06, 0);
    entry += 0x14;
    write_be16(entry + 0x00, 0);
    write_be16(entry + 0x04, 0x1100);
    write_be16(entry + 0x06, 10);
    write_be32(entry + 0x0C, 4);

    memcpy(bytes + RARC_STRINGS, "ROOT\0.\0..\0file.bin\0", 20);
    bytes[RARC_DATA + 0] = 0xDE;
    bytes[RARC_DATA + 1] = 0xAD;
    bytes[RARC_DATA + 2] = 0xBE;
    bytes[RARC_DATA + 3] = 0xEF;
    return write_file(path, bytes, sizeof(bytes));
}

#ifdef _WIN32
static int test_windows_real_journeys(void) {
    static const uint8_t payload[] = {0x4C, 0x4F, 0x4E, 0x47};
    static const uint8_t rarc_data[] = {0xDE, 0xAD, 0xBE, 0xEF};
#ifdef CONFLUENCE_DOL_YAML
    static const char yaml_data[] = "name: Confluence\n";
#endif
    int result = 1;
    TestCleanupRegistry cleanup_registry = {0};
    GCArc* archive = NULL;
#ifdef CONFLUENCE_DOL_YAML
    ConfluenceYamlNode* yaml = NULL;
#endif
    char* root = NULL;
    char* unicode_root = NULL;
    char* directory_247 = NULL;
    char* directory_248 = NULL;
    char* file_259 = NULL;
    char* file_260 = NULL;
    char* long_directory_253 = NULL;
    char* long_directory_255 = NULL;
    char* dol_path = NULL;
    char* rarc_path = NULL;
    char* yaml_path = NULL;
    char* payload_253 = NULL;
    char* payload_255 = NULL;
    char* nested_path = NULL;
    char* extract_path = NULL;
    char* extracted_root = NULL;
    char* extracted_file = NULL;
    char* current_directory = NULL;
    char* absolute = NULL;
    char* forward_absolute = NULL;
    char* drive_relative = NULL;
    char* rooted = NULL;
    char* dotted = NULL;
    char* dotdot = NULL;
    char* extended = NULL;
    wchar_t* cleanup_wide = NULL;
    wchar_t* prepared = NULL;

    root = test_create_unique_root(&cleanup_registry);
    unicode_root =
        root == NULL ? NULL : test_join_utf8(root, "\\unicode-\xE8\xB3\x87\xE7\x94\xA2-\xF0\x9F\x9A\x80");
    if (root == NULL || unicode_root == NULL ||
        !test_register_cleanup_path(&cleanup_registry, unicode_root,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        confluence_directory_create(unicode_root) != 0) {
        fprintf(stderr, "Could not create the unique Unicode Windows test root\n");
        goto cleanup;
    }

    cleanup_wide = confluence_utf8_to_wide(root);
    wchar_t* absolute_root =
        malloc((size_t)CONFLUENCE_WINDOWS_PATH_CAPACITY * sizeof(wchar_t));
    wchar_t volume_root[MAX_PATH];
    wchar_t filesystem_name[MAX_PATH];
    DWORD maximum_component = 0;
    DWORD absolute_root_length =
        cleanup_wide == NULL || absolute_root == NULL
            ? 0
            : GetFullPathNameW(cleanup_wide, CONFLUENCE_WINDOWS_PATH_CAPACITY, absolute_root, NULL);
    if (cleanup_wide == NULL || absolute_root == NULL ||
        absolute_root_length == 0 || absolute_root_length >= 246 ||
        !GetVolumePathNameW(absolute_root, volume_root, MAX_PATH) ||
        !GetVolumeInformationW(volume_root, NULL, 0, NULL, &maximum_component, NULL,
                               filesystem_name, MAX_PATH) ||
        _wcsicmp(filesystem_name, L"NTFS") != 0 || maximum_component < 255) {
        free(absolute_root);
        fprintf(stderr, "The Windows test requires NTFS with 255-character components\n");
        goto cleanup;
    }
    free(absolute_root);
    free(cleanup_wide);
    cleanup_wide = NULL;

    size_t root_length = strlen(root);
    directory_247 = test_extend_utf8_path(root, root_length + 247U - absolute_root_length, 'q');
    directory_248 = test_extend_utf8_path(root, root_length + 248U - absolute_root_length, 'r');
    file_259 = directory_247 == NULL ? NULL : test_join_utf8(directory_247, "\\fffffffffff");
    file_260 = directory_247 == NULL ? NULL : test_join_utf8(directory_247, "\\gggggggggggg");
    if (directory_247 == NULL || directory_248 == NULL || file_259 == NULL || file_260 == NULL ||
        !test_register_cleanup_path(&cleanup_registry, directory_247,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, directory_248,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, file_259, CONFLUENCE_WINDOWS_FILE_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, file_260, CONFLUENCE_WINDOWS_FILE_PATH) ||
        confluence_directory_create(directory_247) != 0 ||
        confluence_directory_create(directory_248) != 0 ||
        write_file(file_259, payload, sizeof(payload)) != 0 ||
        write_file(file_260, payload, sizeof(payload)) != 0 ||
        !file_matches(file_259, payload, sizeof(payload)) ||
        !file_matches(file_260, payload, sizeof(payload))) {
        fprintf(stderr, "The real Windows 247/248 and 259/260 transitions failed\n");
        goto cleanup;
    }

    char component_253[254];
    char component_255[256];
    memset(component_253, 'l', sizeof(component_253) - 1);
    component_253[sizeof(component_253) - 1] = '\0';
    memset(component_255, 'm', sizeof(component_255) - 1);
    component_255[sizeof(component_255) - 1] = '\0';
    long_directory_253 = test_join3_utf8(unicode_root, "\\", component_253);
    long_directory_255 = test_join3_utf8(unicode_root, "\\", component_255);
    dol_path = long_directory_253 == NULL ? NULL : test_join_utf8(long_directory_253, "\\test.dol");
    rarc_path = long_directory_253 == NULL ? NULL : test_join_utf8(long_directory_253, "\\test.arc");
#ifdef CONFLUENCE_DOL_YAML
    yaml_path = long_directory_253 == NULL ? NULL : test_join_utf8(long_directory_253, "\\test.yaml");
#endif
    payload_253 = long_directory_253 == NULL ? NULL : test_join_utf8(long_directory_253, "\\payload.bin");
    payload_255 = long_directory_255 == NULL ? NULL : test_join_utf8(long_directory_255, "\\limit.bin");
    nested_path = long_directory_253 == NULL ? NULL : test_join_utf8(long_directory_253, "\\nested");
    extract_path = nested_path == NULL ? NULL : test_join_utf8(nested_path, "\\extracted");
    extracted_root = extract_path == NULL ? NULL : test_join_utf8(extract_path, "\\ROOT");
    extracted_file = extract_path == NULL ? NULL : test_join_utf8(extract_path, "\\file.bin");
    if (long_directory_253 == NULL || long_directory_255 == NULL || dol_path == NULL || rarc_path == NULL ||
        payload_253 == NULL || payload_255 == NULL || nested_path == NULL || extract_path == NULL ||
        extracted_root == NULL || extracted_file == NULL
#ifdef CONFLUENCE_DOL_YAML
        || yaml_path == NULL
#endif
    ) {
        fprintf(stderr, "Could not allocate the Windows long-path journeys\n");
        goto cleanup;
    }

    if (!test_register_cleanup_path(&cleanup_registry, long_directory_253,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, long_directory_255,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, nested_path,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, extract_path,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, extracted_root,
                                    CONFLUENCE_WINDOWS_DIRECTORY_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, dol_path, CONFLUENCE_WINDOWS_FILE_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, rarc_path, CONFLUENCE_WINDOWS_FILE_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, payload_253, CONFLUENCE_WINDOWS_FILE_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, payload_255, CONFLUENCE_WINDOWS_FILE_PATH) ||
        !test_register_cleanup_path(&cleanup_registry, extracted_file, CONFLUENCE_WINDOWS_FILE_PATH)
#ifdef CONFLUENCE_DOL_YAML
        || !test_register_cleanup_path(&cleanup_registry, yaml_path, CONFLUENCE_WINDOWS_FILE_PATH)
#endif
    ) {
        fprintf(stderr, "Could not register all Windows cleanup paths\n");
        goto cleanup;
    }

    if (confluence_directory_create(long_directory_253) != 0 ||
        confluence_directory_create(long_directory_255) != 0 ||
        write_file(payload_253, payload, sizeof(payload)) != 0 ||
        write_file(payload_255, payload, sizeof(payload)) != 0 ||
        !file_matches(payload_253, payload, sizeof(payload)) ||
        !file_matches(payload_255, payload, sizeof(payload))) {
        fprintf(stderr, "The 253/255-component Windows journey did not round-trip\n");
        goto cleanup;
    }

    uint8_t dol_bytes[0x100] = {0};
    if (write_file(dol_path, dol_bytes, sizeof(dol_bytes)) != 0 ||
        write_minimal_rarc(rarc_path) != 0) {
        fprintf(stderr, "Could not create long-path DOL/RARC inputs\n");
        goto cleanup;
    }
#ifdef CONFLUENCE_DOL_YAML
    if (write_file(yaml_path, yaml_data, sizeof(yaml_data) - 1) != 0) {
        fprintf(stderr, "Could not create the long-path YAML input\n");
        goto cleanup;
    }
#endif

    DOLFile dol;
    if (dol_load(&dol, dol_path) != 0) {
        fprintf(stderr, "dol_load could not open an extended Unicode path\n");
        goto cleanup;
    }
    dol_free(&dol);

    archive = gc_arc_open_file(rarc_path);
    if (archive == NULL || gc_arc_extract_all(archive, extract_path) != 0) {
        fprintf(stderr, "RARC open/extraction failed below an extended Unicode path\n");
        goto cleanup;
    }
    gc_arc_close(archive);
    archive = NULL;
    if (!file_matches(extracted_file, rarc_data, sizeof(rarc_data))) {
        fprintf(stderr, "RARC extraction produced the wrong bytes\n");
        goto cleanup;
    }

#ifdef CONFLUENCE_DOL_YAML
    yaml = confluence_yaml_parse_file(yaml_path);
    const char* name = yaml == NULL ? NULL : confluence_yaml_get_str(yaml, "name");
    if (name == NULL || strcmp(name, "Confluence") != 0) {
        fprintf(stderr, "YAML parsing failed below an extended Unicode path\n");
        goto cleanup;
    }
    confluence_yaml_free(yaml);
    yaml = NULL;
#endif

    wchar_t* current_wide =
        malloc((size_t)CONFLUENCE_WINDOWS_PATH_CAPACITY * sizeof(wchar_t));
    if (current_wide == NULL ||
        GetCurrentDirectoryW(CONFLUENCE_WINDOWS_PATH_CAPACITY, current_wide) == 0) {
        free(current_wide);
        fprintf(stderr, "Could not capture the Windows test directory\n");
        goto cleanup;
    }
    current_directory = test_wide_to_utf8(current_wide);
    free(current_wide);
    absolute = current_directory == NULL ? NULL : test_join3_utf8(current_directory, "\\", payload_253);
    forward_absolute = absolute == NULL ? NULL : test_join_utf8("", absolute);
    if (forward_absolute != NULL) {
        for (char* cursor = forward_absolute; *cursor != '\0'; cursor++) {
            if (*cursor == '\\') {
                *cursor = '/';
            }
        }
    }
    if (current_directory != NULL && strlen(current_directory) >= 2 && current_directory[1] == ':') {
        char drive_prefix[3] = {current_directory[0], ':', '\0'};
        drive_relative = test_join_utf8(drive_prefix, payload_253);
    }
    rooted = absolute == NULL || strlen(absolute) < 3 ? NULL : test_join_utf8("", absolute + 2);
    dotted = test_join_utf8(".\\", payload_253);
    dotdot = test_join3_utf8(root, "\\..\\", payload_253);
    cleanup_wide = confluence_utf8_to_wide(payload_253);
    prepared = cleanup_wide == NULL
                   ? NULL
                   : confluence_prepare_wide_windows_path(cleanup_wide, CONFLUENCE_WINDOWS_FILE_PATH, NULL);
    extended = prepared == NULL ? NULL : test_wide_to_utf8(prepared);
    free(prepared);
    prepared = NULL;
    free(cleanup_wide);
    cleanup_wide = NULL;

    if (absolute == NULL || forward_absolute == NULL || drive_relative == NULL || rooted == NULL ||
        dotted == NULL || dotdot == NULL || extended == NULL ||
        !file_matches(payload_253, payload, sizeof(payload)) ||
        !file_matches(absolute, payload, sizeof(payload)) ||
        !file_matches(forward_absolute, payload, sizeof(payload)) ||
        !file_matches(drive_relative, payload, sizeof(payload)) ||
        !file_matches(rooted, payload, sizeof(payload)) ||
        !file_matches(dotted, payload, sizeof(payload)) ||
        !file_matches(dotdot, payload, sizeof(payload)) ||
        !file_matches(extended, payload, sizeof(payload))) {
        fprintf(stderr, "A real Windows path class did not round-trip\n");
        goto cleanup;
    }

    result = 0;

cleanup:
    if (archive != NULL) {
        gc_arc_close(archive);
    }
#ifdef CONFLUENCE_DOL_YAML
    if (yaml != NULL) {
        confluence_yaml_free(yaml);
    }
#endif
    free(prepared);
    free(cleanup_wide);
    free(extended);
    free(dotdot);
    free(dotted);
    free(rooted);
    free(drive_relative);
    free(forward_absolute);
    free(absolute);
    free(current_directory);
    free(extracted_file);
    free(extracted_root);
    free(extract_path);
    free(nested_path);
    free(payload_255);
    free(payload_253);
    free(yaml_path);
    free(rarc_path);
    free(dol_path);
    free(long_directory_255);
    free(long_directory_253);
    free(file_260);
    free(file_259);
    free(directory_248);
    free(directory_247);
    free(unicode_root);
    free(root);
    if (test_cleanup_paths(&cleanup_registry) != 0) {
        result = 1;
    }
    return result;
}
#endif

int main(void) {
#ifdef _WIN32
    if (test_windows_path_oracle() != 0) {
        return 1;
    }
    return test_windows_real_journeys();
#else
    static const char root[] = "confluence-\xE8\xB3\x87\xE7\x94\xA2-\xF0\x9F\x9A\x80";
    static const uint8_t rarc_data[] = {0xDE, 0xAD, 0xBE, 0xEF};
#ifdef CONFLUENCE_DOL_YAML
    static const char yaml_data[] = "name: Confluence\n";
#endif
    int result = 0;
    int cleanup_failed = 0;
    int extract_result = 0;
    GCArc* archive = NULL;
#ifdef CONFLUENCE_DOL_YAML
    ConfluenceYamlNode* yaml = NULL;
#endif
    char dol_path[256];
    char rarc_path[256];
    char nested_path[256];
    char extract_path[256];
    char extracted_root[512];
    char extracted_file[512];
#ifdef CONFLUENCE_DOL_YAML
    char yaml_path[256];
#endif
    snprintf(dol_path, sizeof(dol_path), "%s/test.dol", root);
    snprintf(rarc_path, sizeof(rarc_path), "%s/test.arc", root);
    snprintf(nested_path, sizeof(nested_path), "%s/nested", root);
    snprintf(extract_path, sizeof(extract_path), "%s/nested/extracted", root);
    snprintf(extracted_root, sizeof(extracted_root), "%s/ROOT", extract_path);
    snprintf(extracted_file, sizeof(extracted_file), "%s/file.bin", extract_path);
#ifdef CONFLUENCE_DOL_YAML
    snprintf(yaml_path, sizeof(yaml_path), "%s/test.yaml", root);
#endif

    if (confluence_directory_create(root) != 0) {
        fprintf(stderr, "Could not create the Unicode test directory\n");
        return 1;
    }

    uint8_t dol_bytes[0x100] = {0};
    if (write_file(dol_path, dol_bytes, sizeof(dol_bytes)) != 0) {
        fprintf(stderr, "Could not write a DOL below the Unicode test directory\n");
        result = 2;
        goto cleanup;
    }
    if (write_minimal_rarc(rarc_path) != 0) {
        fprintf(stderr, "Could not write a RARC below the Unicode test directory\n");
        result = 3;
        goto cleanup;
    }
#ifdef CONFLUENCE_DOL_YAML
    if (write_file(yaml_path, yaml_data, sizeof(yaml_data) - 1) != 0) {
        fprintf(stderr, "Could not write YAML below the Unicode test directory\n");
        result = 4;
        goto cleanup;
    }
#endif

    DOLFile dol;
    if (dol_load(&dol, dol_path) != 0) {
        fprintf(stderr, "dol_load could not open a Unicode path\n");
        result = 5;
        goto cleanup;
    }
    dol_free(&dol);

    archive = gc_arc_open_file(rarc_path);
    if (archive == NULL) {
        fprintf(stderr, "gc_arc_open_file could not open a Unicode path\n");
        result = 6;
        goto cleanup;
    }
    extract_result = gc_arc_extract_all(archive, extract_path);
    gc_arc_close(archive);
    archive = NULL;
    if (extract_result != 0 || !file_matches(extracted_file, rarc_data, sizeof(rarc_data))) {
        fprintf(stderr, "gc_arc_extract_all did not write the expected bytes below a Unicode path\n");
        result = 7;
        goto cleanup;
    }

#ifdef CONFLUENCE_DOL_YAML
    yaml = confluence_yaml_parse_file(yaml_path);
    const char* name = yaml == NULL ? NULL : confluence_yaml_get_str(yaml, "name");
    if (name == NULL || strcmp(name, "Confluence") != 0) {
        fprintf(stderr, "confluence_yaml_parse_file did not read the expected value from a Unicode path\n");
        result = 8;
        goto cleanup;
    }
    confluence_yaml_free(yaml);
    yaml = NULL;
#endif

cleanup:
    if (archive != NULL) {
        gc_arc_close(archive);
    }
#ifdef CONFLUENCE_DOL_YAML
    if (yaml != NULL) {
        confluence_yaml_free(yaml);
    }
#endif
    cleanup_failed |= test_remove_posix_path(extracted_file) != 0;
    cleanup_failed |= test_remove_posix_path(extracted_root) != 0;
    cleanup_failed |= test_remove_posix_path(extract_path) != 0;
    cleanup_failed |= test_remove_posix_path(nested_path) != 0;
#ifdef CONFLUENCE_DOL_YAML
    cleanup_failed |= test_remove_posix_path(yaml_path) != 0;
#endif
    cleanup_failed |= test_remove_posix_path(rarc_path) != 0;
    cleanup_failed |= test_remove_posix_path(dol_path) != 0;
    cleanup_failed |= test_remove_posix_path(root) != 0;
    return result == 0 && cleanup_failed ? 9 : result;
#endif
}
