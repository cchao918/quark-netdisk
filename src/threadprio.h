#pragma once
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/ioprio.h>

// 后台传输/扫描线程降低 CPU 与磁盘 IO 优先级，减少对界面和其他程序的抢占
static inline void lowerCurrentThreadPriority() {
    setpriority(PRIO_PROCESS, 0, 10);
#ifdef SYS_ioprio_set
    syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, 0, IOPRIO_PRIO_VALUE(IOPRIO_CLASS_BE, 7));
#endif
}
