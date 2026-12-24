// Role: version numbers, those of Azur and of the packages.
// Receives: texts like "1.2.0".
// Produces: three numbers, and their comparison.

#ifndef AZUR_VERSION_H
#define AZUR_VERSION_H

#include <stdbool.h>

#define AZUR_VERSION "0.8.0"

// Reads exactly three numbers separated by points. Returns false for any other text, such as
// the name of a branch: it can then only be compared to itself.
bool version_parse(const char *text, int numbers[3]);

// Negative if left is older, 0 if they are equal, positive if left is newer.
int version_compare(const int left[3], const int right[3]);

// Can a program written for one work with the other? The first number must be the same, and
// also the second one before 1.0.0, when everything can still change.
bool version_is_compatible(const int left[3], const int right[3]);

#endif
