/**
 * port_namelist.c - a folder of named files shown as a list
 * (port_namelist.h). Shared by port_mpsettings.c and port_wsets.c, which
 * used to carry a copy each.
 */
#ifndef _WIN32
#define _FILE_OFFSET_BITS 64   /* as port_profiles.c: readdir on 64-bit-inode filesystems */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include <ultra64.h>
#include "port_namelist.h"

extern const char *portRootPath(const char *name);   /* main.c */
extern void portConLogf(const char *fmt, ...);         /* port_console.c */

const char *portNameListPath(const struct portnamelist *l, const char *name)
{
    char rel[PORT_NAMELIST_NAME_MAX + 64];

    snprintf(rel, sizeof(rel), "%s/%s%s", l->dir, name, l->ext);
    return portRootPath(rel);
}

static int nameListCmp(const void *a, const void *b)
{
    return strcmp((const char *) a, (const char *) b);
}

void portNameListEnsureDir(const struct portnamelist *l)
{
    const char *dirs[2];
    s32 i;

    dirs[0] = "Data";
    dirs[1] = l->dir;
    for (i = 0; i < 2; i++)
    {
        const char *dir = portRootPath(dirs[i]);
        struct stat st;

        if (stat(dir, &st) != 0)
        {
#ifdef _WIN32
            _mkdir(dir);
#else
            mkdir(dir, 0755);
#endif
        }
    }
}

void portNameListRescan(struct portnamelist *l)
{
    const size_t extlen = strlen(l->ext);
    DIR *d;
    struct dirent *de;
    s32 warned = 0;

    l->count = 0;
    d = opendir(portRootPath(l->dir));
    if (d == NULL)
    {
        return;
    }
    while ((de = readdir(d)) != NULL)
    {
        const size_t len = strlen(de->d_name);

        if (len <= extlen || strcmp(de->d_name + len - extlen, l->ext) != 0 || len - extlen >= PORT_NAMELIST_NAME_MAX)
        {
            continue;
        }
        if (l->count == PORT_NAMELIST_MAX)
        {   /* full: keep the alphabetically first PORT_NAMELIST_MAX, whatever
             * order the folder lists them in (the profile list's rule) */
            char name[PORT_NAMELIST_NAME_MAX];
            s32 last = 0;
            s32 k;

            if (!warned)
            {
                portConLogf("ge: %s: more than %d %s in %s - only the first %d alphabetically are listed\n",
                            l->tag, PORT_NAMELIST_MAX, l->noun, l->dir, PORT_NAMELIST_MAX);
                warned = 1;
            }
            snprintf(name, sizeof(name), "%.*s", (int) (len - extlen), de->d_name);
            for (k = 1; k < l->count; k++)
            {
                if (strcmp(l->names[k], l->names[last]) > 0)
                {
                    last = k;
                }
            }
            if (strcmp(name, l->names[last]) < 0)
            {
                snprintf(l->names[last], PORT_NAMELIST_NAME_MAX, "%s", name);
            }
            continue;
        }
        snprintf(l->names[l->count++], PORT_NAMELIST_NAME_MAX, "%.*s", (int) (len - extlen), de->d_name);
    }
    closedir(d);
    qsort(l->names, (size_t) l->count, PORT_NAMELIST_NAME_MAX, nameListCmp);
}

s32 portNameListCount(struct portnamelist *l)
{
    if (l->count < 0)
    {
        portNameListRescan(l);
    }
    return l->count;
}

const char *portNameListName(struct portnamelist *l, s32 i)
{
    return (i >= 0 && i < portNameListCount(l)) ? l->names[i] : "";
}

/* A name a file can carry: no leading / trailing space, no trailing dot, none
 * of \ / : * ? " < > | (the keyboard can type '?'). 0 = nothing usable left. */
s32 portNameClean(const char *in, char *out, s32 n)
{
    s32 len = 0;
    s32 i;

    while (*in == ' ')
    {
        in++;
    }
    for (i = 0; in[i] != '\0' && len < n - 1; i++)
    {
        const char c = in[i];

        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"'
            || c == '<' || c == '>' || c == '|' || (unsigned char) c < 0x20)
        {
            continue;
        }
        out[len++] = c;
    }
    while (len > 0 && (out[len - 1] == ' ' || out[len - 1] == '.'))
    {
        len--;
    }
    out[len] = '\0';
    {
        extern s32 portNameIsReserved(const char *name);   /* port_profiles.c */

        if (portNameIsReserved(out))
        {
            return 0;   /* CON, NUL... would open a device, not a file */
        }
    }
    return len > 0;
}

void portNameListSetCurrent(struct portnamelist *l, const char *name)
{
    snprintf(l->current, sizeof(l->current), "%s", (name != NULL) ? name : "");
}

void portNameListChanged(struct portnamelist *l)
{
    l->count = -1;
}

s32 portNameListDelete(struct portnamelist *l, const char *name)
{
    if (remove(portNameListPath(l, name)) != 0)
    {
        portConLogf("ge: %s: cannot delete %s\n", l->tag, portNameListPath(l, name));
        return 0;
    }
    portConLogf("ge: %s: deleted %s\n", l->tag, name);
    if (strcmp(l->current, name) == 0)
    {
        l->current[0] = '\0';
    }
    l->count = -1;
    return 1;
}
