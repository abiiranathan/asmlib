/*==============================================================================
 * env.c - the environment interface
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * getenv/setenv/unsetenv/putenv/clearenv implemented over the standard
 * `environ` vector. The vector normally belongs to the C runtime; when the
 * library is used freestanding and no `environ` exists (a weak reference), it
 * starts empty and is managed internally instead.
 *
 * setenv/putenv allocate replacement entries with the asmlib heap so the whole
 * path stays libc-free. Entries are never freed individually (the C interface
 * gives no way to know whether a caller-owned putenv string is safe to free).
 *============================================================================*/

#include <stddef.h>

#include "portable.h"

#define L_EINVAL   22
#define L_ENOMEM   12

#if defined(__GNUC__) || defined(__clang__)
extern char **environ __attribute__((weak));
#else
extern char **environ;
#endif

/* Used only when the platform/runtime provides no environ symbol at all. */
static char *L_fallback_environ[1];

/* The vector last allocated by this module (NULL when we still point at the
 * runtime's vector). */
static char **L_owned;
static size_t L_owned_cap;

static char ***L_slot(void) {
    /* A weak undefined `environ` reads as NULL; fall back to our own vector. */
    return environ != NULL ? &environ : (char ***)&L_fallback_environ;
}

static size_t L_env_count(char **env) {
    size_t n = 0;
    if (env != NULL) {
        while (env[n] != NULL) n++;
    }
    return n;
}

static int L_valid_name(const char *name) {
    const char *p = name;
    if (p == NULL || *p == '\0') return 0;
    while (*p != '\0') {
        if (*p == '=') return 0;
        p++;
    }
    return 1;
}

/* Make room for one more pointer in the active vector and return it. */
static char **L_reserve(size_t need) {
    char ***slot = L_slot();
    char **env = *slot;
    char **fresh;
    size_t count = L_env_count(env);
    size_t cap;
    size_t i;

    if (env == L_owned && L_owned_cap >= need)
        return env;

    cap = need < 8 ? 8 : need + 8;
    if (env != NULL && env != L_owned) {
        /* The vector came from the C runtime; copy it into our own storage. */
        fresh = (char **)ASM_LIBC(malloc)(cap * sizeof(char *));
        if (fresh == NULL) return NULL;
        for (i = 0; i < count; i++) fresh[i] = env[i];
        fresh[count] = NULL;
        L_owned = fresh;
        L_owned_cap = cap;
        *slot = fresh;
        return fresh;
    }

    fresh = (char **)ASM_LIBC(realloc)(env, cap * sizeof(char *));
    if (fresh == NULL) return NULL;
    fresh[count] = NULL;
    L_owned = fresh;
    L_owned_cap = cap;
    *slot = fresh;
    return fresh;
}

char *ASM_LIBC(getenv)(const char *name) {
    char **env;
    size_t n;

    if (!L_valid_name(name)) return NULL;
    n = ASM_LIBC(strlen)(name);
    env = *L_slot();
    if (env != NULL) {
        for (size_t i = 0; env[i] != NULL; i++) {
            if (ASM_LIBC(strncmp)(env[i], name, n) == 0 && env[i][n] == '=')
                return env[i] + n + 1;
        }
    }
    return NULL;
}

int ASM_LIBC(setenv)(const char *name, const char *value, int overwrite) {
    char **env;
    char *entry;
    size_t nlen, vlen, count, i;

    if (!L_valid_name(name) || value == NULL) {
        ASM_LIBC(errno) = L_EINVAL;
        return -1;
    }
    if (!overwrite && ASM_LIBC(getenv)(name) != NULL)
        return 0;

    nlen = ASM_LIBC(strlen)(name);
    vlen = ASM_LIBC(strlen)(value);
    entry = (char *)ASM_LIBC(malloc)(nlen + vlen + 2);
    if (entry == NULL) {
        ASM_LIBC(errno) = L_ENOMEM;
        return -1;
    }
    ASM_LIBC(memcpy)(entry, name, nlen);
    entry[nlen] = '=';
    ASM_LIBC(memcpy)(entry + nlen + 1, value, vlen + 1);

    env = *L_slot();
    count = L_env_count(env);
    for (i = 0; i < count; i++) {
        if (ASM_LIBC(strncmp)(env[i], name, nlen) == 0 && env[i][nlen] == '=') {
            env[i] = entry;
            return 0;
        }
    }

    env = L_reserve(count + 2);
    if (env == NULL) {
        ASM_LIBC(free)(entry);
        ASM_LIBC(errno) = L_ENOMEM;
        return -1;
    }
    env[count] = entry;
    env[count + 1] = NULL;
    return 0;
}

int ASM_LIBC(unsetenv)(const char *name) {
    char **env;
    size_t nlen, count, i;

    if (!L_valid_name(name)) {
        ASM_LIBC(errno) = L_EINVAL;
        return -1;
    }
    nlen = ASM_LIBC(strlen)(name);
    env = *L_slot();
    count = L_env_count(env);
    for (i = 0; i < count; i++) {
        if (ASM_LIBC(strncmp)(env[i], name, nlen) == 0 && env[i][nlen] == '=') {
            for (size_t j = i; j < count; j++) env[j] = env[j + 1];
            return 0;
        }
    }
    return 0;
}

int ASM_LIBC(putenv)(char *string) {
    char *eq;
    char **env;
    size_t nlen, count, i;

    if (string == NULL || (eq = ASM_LIBC(strchr)(string, '=')) == NULL ||
        eq == string) {
        ASM_LIBC(errno) = L_EINVAL;
        return -1;
    }
    nlen = (size_t)(eq - string);
    env = *L_slot();
    count = L_env_count(env);
    for (i = 0; i < count; i++) {
        if (ASM_LIBC(strncmp)(env[i], string, nlen) == 0 &&
            env[i][nlen] == '=') {
            env[i] = string;
            return 0;
        }
    }

    env = L_reserve(count + 2);
    if (env == NULL) {
        ASM_LIBC(errno) = L_ENOMEM;
        return -1;
    }
    env[count] = string;
    env[count + 1] = NULL;
    return 0;
}

int ASM_LIBC(clearenv)(void) {
    char **env = *L_slot();
    if (env != NULL) env[0] = NULL;
    return 0;
}
