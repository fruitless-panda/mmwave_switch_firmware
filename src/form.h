/* Reads fields from an application/x-www-form-urlencoded body. */
#ifndef FORM_H
#define FORM_H

#include <stddef.h>

/*
 * Copy the decoded value of field name into out.
 * Returns its length, -ENOENT if missing, -EINVAL if malformed, -ENOSPC if too long.
 */
int form_get(const char *body, const char *name, char *out, size_t out_size);

#endif
