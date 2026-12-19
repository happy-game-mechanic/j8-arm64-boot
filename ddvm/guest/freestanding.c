#include <stddef.h>

void *memcpy(void *destination, const void *source, size_t length) {
    unsigned char *out = destination;
    const unsigned char *in = source;
    for (size_t i = 0u; i < length; ++i) out[i] = in[i];
    return destination;
}

void *memmove(void *destination, const void *source, size_t length) {
    unsigned char *out = destination;
    const unsigned char *in = source;
    if (out < in) {
        for (size_t i = 0u; i < length; ++i) out[i] = in[i];
    } else if (out > in) {
        while (length != 0u) {
            --length;
            out[length] = in[length];
        }
    }
    return destination;
}

void *memset(void *destination, int value, size_t length) {
    unsigned char *out = destination;
    for (size_t i = 0u; i < length; ++i) out[i] = (unsigned char)value;
    return destination;
}

int memcmp(const void *left, const void *right, size_t length) {
    const unsigned char *a = left;
    const unsigned char *b = right;
    for (size_t i = 0u; i < length; ++i) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

size_t strlen(const char *text) {
    size_t length = 0u;
    while (text[length] != '\0') ++length;
    return length;
}

size_t strnlen(const char *text, size_t maximum) {
    size_t length = 0u;
    while (length < maximum && text[length] != '\0') ++length;
    return length;
}

int strncmp(const char *left, const char *right, size_t length) {
    for (size_t i = 0u; i < length; ++i) {
        const unsigned char a = (unsigned char)left[i];
        const unsigned char b = (unsigned char)right[i];
        if (a != b) return a < b ? -1 : 1;
        if (a == 0u) return 0;
    }
    return 0;
}

int strcmp(const char *left, const char *right) {
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return (unsigned char)*left - (unsigned char)*right;
}

int atoi(const char *text) {
    int sign = 1;
    int value = 0;
    while (*text == ' ' || *text == '\\t' || *text == '\\n' || *text == '\\r') ++text;
    if (*text == '-' || *text == '+') {
        if (*text == '-') sign = -1;
        ++text;
    }
    while (*text >= '0' && *text <= '9') {
        value = value * 10 + (*text - '0');
        ++text;
    }
    return sign * value;
}

char *strchr(const char *text, int character) {
    const char wanted = (char)character;
    for (;;) {
        if (*text == wanted) return (char *)text;
        if (*text == '\0') return NULL;
        ++text;
    }
}

char *strncpy(char *destination, const char *source, size_t length) {
    size_t i = 0u;
    for (; i < length && source[i] != '\0'; ++i) destination[i] = source[i];
    for (; i < length; ++i) destination[i] = '\0';
    return destination;
}
