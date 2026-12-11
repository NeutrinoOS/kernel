#ifndef NEUTRINO_ERROR_H
#define NEUTRINO_ERROR_H

/* Syscall ABI 3: success is nonnegative; failure is -NEUTRINO_E*.
 * These numbers belong to Neutrino, independently of the host/libc errno ABI.
 * Values are permanent: append new values, never renumber or reuse one.
 * EAGAIN also represents would-block and a changed futex value.
 */
enum neutrino_error {
    NEUTRINO_OK = 0,
    NEUTRINO_EPERM = 1,
    NEUTRINO_ENOENT = 2,
    NEUTRINO_ESRCH = 3,
    NEUTRINO_EINTR = 4,
    NEUTRINO_EIO = 5,
    NEUTRINO_ENOEXEC = 8,
    NEUTRINO_EBADF = 9,
    NEUTRINO_ECHILD = 10,
    NEUTRINO_EAGAIN = 11,
    NEUTRINO_ENOMEM = 12,
    NEUTRINO_EACCES = 13,
    NEUTRINO_EFAULT = 14,
    NEUTRINO_EBUSY = 16,
    NEUTRINO_EEXIST = 17,
    NEUTRINO_ENODEV = 19,
    NEUTRINO_ENOTDIR = 20,
    NEUTRINO_EISDIR = 21,
    NEUTRINO_EINVAL = 22,
    NEUTRINO_EMFILE = 24,
    NEUTRINO_ENOTTY = 25,
    NEUTRINO_ENOSPC = 28,
    NEUTRINO_ESPIPE = 29,
    NEUTRINO_EROFS = 30,
    NEUTRINO_EPIPE = 32,
    NEUTRINO_ERANGE = 34,
    NEUTRINO_ENAMETOOLONG = 36,
    NEUTRINO_ENOSYS = 38,
    NEUTRINO_ENOTEMPTY = 39,
    NEUTRINO_EOVERFLOW = 75,
    NEUTRINO_ENOTSUP = 95,
    NEUTRINO_ETIMEDOUT = 110,
    NEUTRINO_EWOULDBLOCK = NEUTRINO_EAGAIN
};

#endif
