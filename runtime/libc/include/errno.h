#ifndef _WASMICC_ERRNO_H
#define _WASMICC_ERRNO_H

int *__wasmicc_errno_loc(void);
#define errno (*__wasmicc_errno_loc())

#define EDOM   33
#define ERANGE 34
#define EILSEQ 84
#define ENOMEM 12
#define EINVAL 22
#define ENOENT 2
#define EBADF  9
#define EIO    5
#define EACCES 13
#define EEXIST 17
#define ENOSYS 38

#endif /* _WASMICC_ERRNO_H */
