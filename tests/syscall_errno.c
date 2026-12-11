#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <neutrino/error.h>
#include "neutrino_errno.h"

int main(void) {
    /* Newlib's ETIMEDOUT and ENOTEMPTY differ from Neutrino's wire numbers. */
    if (neutrino_errno(-NEUTRINO_ETIMEDOUT) != ETIMEDOUT ||
        neutrino_errno(-NEUTRINO_ENOTEMPTY) != ENOTEMPTY ||
        neutrino_errno(-NEUTRINO_EAGAIN) != EAGAIN ||
        neutrino_errno(-9999) != EIO) return 1;
    errno = 0;
    if (open("@sys/no-such-error-test-file", O_RDONLY) != -1 || errno != ENOENT) return 2;
    errno = 0;
    if (close(100000) != -1 || errno != EBADF) return 3;
    errno = 0;
    if (lseek(100000, 0, SEEK_SET) != -1 || errno != EBADF) return 4;
    struct stat metadata;
    errno = 0;
    if (stat("@sys/no-such-error-test-file", &metadata) != -1 || errno != ENOENT) return 5;
    char buffer;
    errno = 0;
    if (read(100000, &buffer, 1) != -1 || errno != EBADF) return 6;
    errno = 0;
    if (rmdir("@sys/no-such-error-test-file") != -1 || errno != ENOENT) return 7;
    return 0;
}
