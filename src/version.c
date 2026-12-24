// Role: version numbers, those of Azur and of the packages.
// Receives: texts like "1.2.0".
// Produces: three numbers, and their comparison.

#include "version.h"

bool version_parse(const char *text, int numbers[3]) {
    for (int i = 0; i < 3; i++) {
        const char *start = text;
        numbers[i] = 0;
        // More than 8 digits could overflow an int.
        while (*text >= '0' && *text <= '9' && text - start < 8) {
            numbers[i] = 10 * numbers[i] + (*text - '0');
            text++;
        }
        // 1.02.0 would become 1.2.0, which is not the name of the tag.
        if (text == start || (*start == '0' && text - start > 1)) {
            return false;
        }
        if (i < 2) {
            if (*text != '.') {
                return false;
            }
            text++;
        }
    }
    return *text == '\0';
}

int version_compare(const int left[3], const int right[3]) {
    for (int i = 0; i < 3; i++) {
        if (left[i] != right[i]) {
            return left[i] < right[i] ? -1 : 1;
        }
    }
    return 0;
}

bool version_is_compatible(const int left[3], const int right[3]) {
    return left[0] == right[0] && (left[0] > 0 || left[1] == right[1]);
}
