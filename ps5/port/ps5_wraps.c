/* What a PS5 title cannot take from the system's libc, linked in by
 * scripts/empacotar.sh with --wrap (a title may not export libc's own names).
 *
 *   getcwd    calls __getcwd, which only the system's own programs have
 *   realpath  refused (EPERM), even for /app0
 *   abort     ends the game with nothing said: its callers go to the log first
 *   exit      the same, and its _exit is refused, which would leave the game
 *             running on past it
 *
 * The first two after ps5platform's ps5_getcwd and ps5_realpath (Mihawk). */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
enum { PATH_BYTES = 1024 };

/* src/host/ps5.cpp */
HIDDEN void ps5_report(const char *what, const void *frame);
HIDDEN _Noreturn void ps5_leave(void);
HIDDEN _Noreturn void ps5_die(void);

int __real_chdir(const char *path);

/* The working folder: every change of it goes through __wrap_chdir. The app's
 * own until then, where src/host/ps5.cpp takes the game first thing. */
static char folder[PATH_BYTES] = "/app0";

HIDDEN char *__wrap_getcwd(char *buffer, size_t size)
{
    const size_t length = strlen(folder) + 1;
    if (buffer ? size < length : (size && size < length))
    {
        errno = size ? ERANGE : EINVAL;
        return NULL;
    }
    if (!buffer && !(buffer = malloc(size ? size : length)))
        return NULL;
    memcpy(buffer, folder, length);
    return buffer;
}

/* By name, each part checked with stat. A title reads no symbolic links. */
HIDDEN char *__wrap_realpath(const char *path, char *resolved)
{
    if (!path || !*path)
    {
        errno = path ? ENOENT : EINVAL;
        return NULL;
    }
    char work[PATH_BYTES];
    size_t length = 0;
    if (path[0] != '/' && strcmp(folder, "/") != 0)
    {
        length = strlen(folder);
        memcpy(work, folder, length);
    }
    for (const char *at = path; *at;)
    {
        while (*at == '/')
            ++at;
        const size_t size = strcspn(at, "/");
        if (!size)
            break;
        if (size == 2 && at[0] == '.' && at[1] == '.')
        {
            while (length && work[length - 1] != '/')
                --length;
            if (length)
                --length;
        }
        else if (size != 1 || at[0] != '.')
        {
            if (length + 1 + size >= sizeof work)
            {
                errno = ENAMETOOLONG;
                return NULL;
            }
            work[length++] = '/';
            memcpy(work + length, at, size);
            length += size;
            work[length] = 0;
            struct stat status;
            if (stat(work, &status) != 0)
                return NULL;
            const char *rest = at + size;
            if (rest[strspn(rest, "/")] && !S_ISDIR(status.st_mode))
            {
                errno = ENOTDIR;
                return NULL;
            }
        }
        at += size;
    }
    if (!length)
        work[length++] = '/';
    work[length] = 0;
    if (!resolved && !(resolved = malloc(PATH_BYTES)))
        return NULL;
    memcpy(resolved, work, length + 1);
    return resolved;
}

HIDDEN int __wrap_chdir(const char *path)
{
    char full[PATH_BYTES];
    if (__real_chdir(path) != 0)
        return -1;
    if (__wrap_realpath(path, full))
        memcpy(folder, full, strlen(full) + 1);
    else if (path[0] == '/' && strlen(path) < sizeof folder)
        memcpy(folder, path, strlen(path) + 1);
    return 0;
}

HIDDEN _Noreturn void __wrap_abort(void)
{
    ps5_report("abort()", __builtin_frame_address(0));
    ps5_die();
}

HIDDEN _Noreturn void __wrap_exit(int status)
{
    if (status)
        ps5_report("exit() with an error", __builtin_frame_address(0));
    ps5_leave();
}
