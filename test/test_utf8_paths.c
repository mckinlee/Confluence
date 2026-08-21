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

int main(void) {
    static const char root[] = "confluence-\xE8\xB3\x87\xE7\x94\xA2-\xF0\x9F\x9A\x80";
    static const uint8_t rarc_data[] = {0xDE, 0xAD, 0xBE, 0xEF};
#ifdef CONFLUENCE_DOL_YAML
    static const char yaml_data[] = "name: Confluence\n";
#endif
    char dol_path[256];
    char rarc_path[256];
    char extract_path[256];
    char extracted_file[512];
#ifdef CONFLUENCE_DOL_YAML
    char yaml_path[256];
#endif
    snprintf(dol_path, sizeof(dol_path), "%s/test.dol", root);
    snprintf(rarc_path, sizeof(rarc_path), "%s/test.arc", root);
#ifdef _WIN32
    snprintf(extract_path, sizeof(extract_path), "%s\\nested\\extracted", root);
    snprintf(extracted_file, sizeof(extracted_file), "%s\\file.bin", extract_path);
#else
    snprintf(extract_path, sizeof(extract_path), "%s/nested/extracted", root);
    snprintf(extracted_file, sizeof(extracted_file), "%s/file.bin", extract_path);
#endif
#ifdef CONFLUENCE_DOL_YAML
    snprintf(yaml_path, sizeof(yaml_path), "%s/test.yaml", root);
#endif

    if (confluence_directory_create(root) != 0 && errno != EEXIST) {
        fprintf(stderr, "Could not create the Unicode test directory\n");
        return 1;
    }

    uint8_t dol_bytes[0x100] = {0};
    if (write_file(dol_path, dol_bytes, sizeof(dol_bytes)) != 0) {
        fprintf(stderr, "Could not write a DOL below the Unicode test directory\n");
        return 2;
    }
    if (write_minimal_rarc(rarc_path) != 0) {
        fprintf(stderr, "Could not write a RARC below the Unicode test directory\n");
        return 3;
    }
#ifdef CONFLUENCE_DOL_YAML
    if (write_file(yaml_path, yaml_data, sizeof(yaml_data) - 1) != 0) {
        fprintf(stderr, "Could not write YAML below the Unicode test directory\n");
        return 4;
    }
#endif

    DOLFile dol;
    if (dol_load(&dol, dol_path) != 0) {
        fprintf(stderr, "dol_load could not open a Unicode path\n");
        return 5;
    }
    dol_free(&dol);

    GCArc* archive = gc_arc_open_file(rarc_path);
    if (archive == NULL) {
        fprintf(stderr, "gc_arc_open_file could not open a Unicode path\n");
        return 6;
    }
    int result = gc_arc_extract_all(archive, extract_path);
    gc_arc_close(archive);
    if (result != 0 || !file_matches(extracted_file, rarc_data, sizeof(rarc_data))) {
        fprintf(stderr, "gc_arc_extract_all did not write the expected bytes below a Unicode path\n");
        return 7;
    }

#ifdef CONFLUENCE_DOL_YAML
    ConfluenceYamlNode* yaml = confluence_yaml_parse_file(yaml_path);
    const char* name = yaml == NULL ? NULL : confluence_yaml_get_str(yaml, "name");
    if (name == NULL || strcmp(name, "Confluence") != 0) {
        confluence_yaml_free(yaml);
        fprintf(stderr, "confluence_yaml_parse_file did not read the expected value from a Unicode path\n");
        return 8;
    }
    confluence_yaml_free(yaml);
#endif
    return 0;
}
