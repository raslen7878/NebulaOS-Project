#ifndef SDK_NEBULA_SDK_TYPES_H
#define SDK_NEBULA_SDK_TYPES_H

typedef unsigned char nebula_u8;
typedef unsigned int nebula_u32;
typedef int nebula_i32;
typedef int nebula_bool;
typedef unsigned int nebula_size;

#define NEBULA_FALSE 0
#define NEBULA_TRUE  1
#define NEBULA_PATH_MAX 256u
#define NEBULA_NAME_MAX 64u

typedef enum {
    NEBULA_OK = 0,
    NEBULA_ERROR = -1,
    NEBULA_INVALID_ARGUMENT = -2,
    NEBULA_NOT_FOUND = -3,
    NEBULA_NO_SPACE = -4,
    NEBULA_END_OF_DIRECTORY = 0
} nebula_result_t;

#endif
