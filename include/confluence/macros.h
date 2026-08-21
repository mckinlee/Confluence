#ifndef CONFLUENCE_MACROS_H
#define CONFLUENCE_MACROS_H

#include "file.h"
#include <sys/stat.h>

#define MKDIR_ONE(p) confluence_directory_create(p)

#if defined(_WIN32)
  #define strdup _strdup
  #define IS_REG_FILE(st) ((st).st_mode & _S_IFREG)
#else
  #define IS_REG_FILE(st) S_ISREG((st).st_mode)
#endif

#if defined(_MSC_VER)
    #include <string.h>
    #define strcasecmp _stricmp
    #define strncasecmp _strnicmp
#else
    #include <strings.h>
#endif

#endif /* CONFLUENCE_MACROS_H */
