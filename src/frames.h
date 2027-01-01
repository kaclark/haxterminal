// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The PTY carries placement and ordering. A local packet carries
// a fixed-size Cairo ARGB32 buffer. The consumer only reads it.
#if defined(__linux__) || defined(__APPLE__)
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#ifdef __ANDROID__
#include <sys/syscall.h>
#endif
#include <unistd.h>

#ifdef __APPLE__
#include <libproc.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/un.h>

// Darwin POSIX shared memory is sized once, in whole VM pages. Unlink
// immediately so only holders of the descriptor can open a mapping.
static inline int frame_open(void) {
    char name[32];
    snprintf(name, sizeof name, "/hax-%08x%08x%08x", arc4random(), arc4random(), arc4random());
    int fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0) return -1;
    if (shm_unlink(name) || fcntl(fd, F_SETFD, FD_CLOEXEC)) {
        close(fd);
        return -1;
    }
    return fd;
}

static inline size_t frame_allocation(size_t bytes) {
    size_t mask = getpagesize() - 1;
    return (bytes + mask) & ~mask;
}

static inline int frame_stride(int width) { return (width*4 + 63) & ~63; }
#else
static inline int frame_open(void) {
#ifdef __ANDROID__
    // Bionic only exposes the wrapper from API 30. Termux targets API 24.
    return syscall(SYS_memfd_create, "hax-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING);
#else
    return memfd_create("hax-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING);
#endif
}
static inline size_t frame_allocation(size_t bytes) { return bytes; }
static inline int frame_stride(int width) { return width*4; }
#define FRAME_SEALS (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_FUTURE_WRITE)
#endif

typedef union {
    struct cmsghdr align;
    unsigned char bytes[CMSG_SPACE(sizeof(int))];
} FrameControl;

typedef struct {
    uint32_t id, ticket;
#ifdef __APPLE__
    uint32_t width, height;
#endif
} FrameMessage;

static inline int frame_valid(int fd, FrameMessage got, unsigned width, unsigned height) {
    size_t bytes = (size_t)frame_stride(width)*height;
    struct stat st;
    if (fstat(fd, &st) || st.st_size != (off_t)frame_allocation(bytes)) return 0;
#ifdef __APPLE__
    // A regular file of the same size could be truncated under the GPU.
    struct pshm_fdinfo info;
    return got.width == width && got.height == height && st.st_uid == geteuid() &&
        proc_pidfdinfo(getpid(), fd, PROC_PIDFDPSHMINFO, &info, sizeof info) == sizeof info &&
        !fcntl(fd, F_SETFD, FD_CLOEXEC);
#else
    (void)got;
    int seals = fcntl(fd, F_GET_SEALS);
    return S_ISREG(st.st_mode) && seals >= 0 && (seals & FRAME_SEALS) == FRAME_SEALS;
#endif
}

static inline int frame_send(int channel, FrameMessage frame, int fd) {
    FrameControl control = {0};
    struct iovec iov = {&frame, sizeof frame};
    struct msghdr msg = {.msg_iov=&iov, .msg_iovlen=1,
        .msg_control=control.bytes, .msg_controllen=sizeof control.bytes};
    struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof fd);
    memcpy(CMSG_DATA(c), &fd, sizeof fd);
    return sendmsg(channel, &msg, MSG_DONTWAIT | MSG_NOSIGNAL) == sizeof frame ? 0 : -1;
}

static inline int frame_receive(int channel, uint32_t id, unsigned width, unsigned height, uint32_t *ticket) {
    // A previous producer may have exited between sendmsg and its PTY marker.
    for (int attempt = 0; attempt < 16; attempt++) {
        FrameMessage got = {0};
        FrameControl control = {0};
        struct iovec iov = {&got, sizeof got};
        struct msghdr msg = {.msg_iov=&iov, .msg_iovlen=1,
            .msg_control=control.bytes, .msg_controllen=sizeof control.bytes};
        int flags = MSG_DONTWAIT;
#ifdef __linux__
        flags |= MSG_CMSG_CLOEXEC;
#endif
        ssize_t n = recvmsg(channel, &msg, flags);
        if (n < 0) break;
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        if (!c || c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) break;
        size_t count = (c->cmsg_len - CMSG_LEN(0))/sizeof(int);
        for (size_t i = 0; i < count; i++) {
            int fd;
            memcpy(&fd, CMSG_DATA(c) + i*sizeof fd, sizeof fd);
            if (count == 1 && !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) &&
                n == sizeof got && got.id == id && got.ticket &&
                frame_valid(fd, got, width, height)) {
                *ticket = got.ticket;
                return fd;
            }
            close(fd);
        }
    }
    return -1;
}
#endif
