#ifndef NEUTRINO_ERRNO_INTERNAL_H
#define NEUTRINO_ERRNO_INTERNAL_H

#include <errno.h>
#include <neutrino/error.h>

/* Never assign a raw kernel number to libc errno: Newlib uses a different ABI. */
static inline int neutrino_errno(long result) {
    switch (result) {
        case -NEUTRINO_EPERM: return EPERM;
        case -NEUTRINO_ENOENT: return ENOENT;
        case -NEUTRINO_ESRCH: return ESRCH;
        case -NEUTRINO_EINTR: return EINTR;
        case -NEUTRINO_EIO: return EIO;
        case -NEUTRINO_ENOEXEC: return ENOEXEC;
        case -NEUTRINO_EBADF: return EBADF;
        case -NEUTRINO_ECHILD: return ECHILD;
        case -NEUTRINO_EAGAIN: return EAGAIN;
        case -NEUTRINO_ENOMEM: return ENOMEM;
        case -NEUTRINO_EACCES: return EACCES;
        case -NEUTRINO_EFAULT: return EFAULT;
        case -NEUTRINO_EBUSY: return EBUSY;
        case -NEUTRINO_EEXIST: return EEXIST;
        case -NEUTRINO_ENODEV: return ENODEV;
        case -NEUTRINO_ENOTDIR: return ENOTDIR;
        case -NEUTRINO_EISDIR: return EISDIR;
        case -NEUTRINO_EINVAL: return EINVAL;
        case -NEUTRINO_EMFILE: return EMFILE;
        case -NEUTRINO_ENOTTY: return ENOTTY;
        case -NEUTRINO_ENOSPC: return ENOSPC;
        case -NEUTRINO_ESPIPE: return ESPIPE;
        case -NEUTRINO_EROFS: return EROFS;
        case -NEUTRINO_EPIPE: return EPIPE;
        case -NEUTRINO_ERANGE: return ERANGE;
        case -NEUTRINO_ENAMETOOLONG: return ENAMETOOLONG;
        case -NEUTRINO_ENOSYS: return ENOSYS;
        case -NEUTRINO_ENOTEMPTY: return ENOTEMPTY;
        case -NEUTRINO_EOVERFLOW: return EOVERFLOW;
        case -NEUTRINO_ENOTSUP: return ENOTSUP;
        case -NEUTRINO_ETIMEDOUT: return ETIMEDOUT;
        default: return EIO;
    }
}
#endif
