// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The PTY carries placement and ordering. A local sequence packet carries
// a size-sealed Cairo ARGB32 buffer. Only the producer can write it.
#ifdef __linux__
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define FRAME_SEALS (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_FUTURE_WRITE)

typedef union {
    struct cmsghdr align;
    unsigned char bytes[CMSG_SPACE(sizeof(int))];
} FrameControl;

typedef struct { uint32_t id, ticket; } FrameMessage;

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

static inline int frame_receive(int channel, uint32_t id, size_t size, uint32_t *ticket) {
    // A previous producer may have exited between sendmsg and its PTY marker.
    for (int attempt = 0; attempt < 16; attempt++) {
        FrameMessage got = {0};
        FrameControl control = {0};
        struct iovec iov = {&got, sizeof got};
        struct msghdr msg = {.msg_iov=&iov, .msg_iovlen=1,
            .msg_control=control.bytes, .msg_controllen=sizeof control.bytes};
        ssize_t n = recvmsg(channel, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (n < 0) break;
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        if (!c || c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) break;
        size_t count = (c->cmsg_len - CMSG_LEN(0))/sizeof(int);
        for (size_t i = 0; i < count; i++) {
            int fd;
            memcpy(&fd, CMSG_DATA(c) + i*sizeof fd, sizeof fd);
            struct stat st;
            int seals = fcntl(fd, F_GET_SEALS);
            if (count == 1 && !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) &&
                n == sizeof got && got.id == id && got.ticket && seals >= 0 &&
                (seals & FRAME_SEALS) == FRAME_SEALS && !fstat(fd, &st) && S_ISREG(st.st_mode) &&
                st.st_size == (off_t)size) {
                *ticket = got.ticket;
                return fd;
            }
            close(fd);
        }
    }
    return -1;
}
#endif
