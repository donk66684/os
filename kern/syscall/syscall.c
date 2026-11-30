#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <error.h>
#include <assert.h>


/* ==================================================================
 * lab5 功能模块一（内核侧）：系统调用分发与各系统调用的内核实现
 *        由 2413740 完成
 * ==================================================================
 * 整条链路的层次：
 *   1) 用户库 user/libs/syscall.c 把 syscall 号放进 a0、参数放进 a1~a5，
 *      执行 ecall；
 *   2) 硬件跳到 __alltraps，保存 trapframe，trap() 把控制权交给
 *      exception_handler()；
 *   3) exception_handler() 识别 CAUSE_USER_ECALL，把 epc 前移 4 字节后
 *      调用本文件的 syscall()；
 *   4) syscall() 从 current->tf 取号，按 syscalls[] 分发表调用对应的
 *      sys_xxx()，再把返回值写回 tf->gpr.a0；
 *   5) 异常返回路径恢复现场，sret 回到用户态，用户程序从 a0 里拿到结果。
 *
 * 约定（必须与用户库保持一致）：
 *   a0 = syscall 号；a1~a5 = 最多 5 个参数；返回值放 a0。
 *
 * 注意：凡是涉及用户指针的参数都不能直接信任，必须先用
 * user_mem_check()/copy_from_user() 检查；本实验里的 do_* 内部已经做了
 * 相应检查，所以这里只负责"取值 + 分发 + 写回"。
 * ================================================================== */

/* 先给出所有系统调用的实现原型，供下面的分发表引用 */
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);

/* 系统调用分发表：下标就是系统调用号，未实现的号保持 NULL。
 * 用指定初始化器（[SYS_xxx] = ...）可以让"编号"与"处理函数"一一对应，
 * 不会因为写错顺序而导致号与实现错位。 */
static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

//lab5 function1 2413740
/* syscall - 从当前进程的 trapframe 中取号、分发、写回返回值
 *
 * 为什么从 current->tf 取而不是从传参取？
 *   异常入口只把 trapframe 指针交给了 trap()，而 trap() 在调用
 *   trap_dispatch() 之前已经把 current->tf 指向它。这样所有系统调用
 *   都能统一"从当前进程的现场里"拿到寄存器，不必层层传参。
 *
 * 非法系统调用号的处理：不 panic，而是按约定返回 -E_INVAL。
 *   用户态传进来的号完全不可信，内核的职责是拒绝它而不是把整机拖垮。 */
void syscall(void)
{
    struct trapframe *tf = current->tf;
    uint64_t arg[5];
    int num = (int)tf->gpr.a0;

    /* 边界检查：既要防越界，也要防表项为 NULL（未实现的系统调用号） */
    if (num >= 0 && num < NUM_SYSCALLS && syscalls[num] != NULL)
    {
        /* 取出 a1~a5 五个参数，统一以 uint64_t 数组传给各 sys_xxx */
        arg[0] = tf->gpr.a1;
        arg[1] = tf->gpr.a2;
        arg[2] = tf->gpr.a3;
        arg[3] = tf->gpr.a4;
        arg[4] = tf->gpr.a5;
        /* 返回值写回 a0：用户库执行完 ecall 后从 a0 读结果 */
        tf->gpr.a0 = syscalls[num](arg);
        return;
    }

    /* 非法/未实现的系统调用号：给用户一个明确的错误码，而不是 panic */
    cprintf("undefined syscall %d, pid = %d, name = %s.\n",
            num, current->pid, get_proc_name(current));
    tf->gpr.a0 = -E_INVAL;
}

/* ------------------------------------------------------------------
 * 各个系统调用的内核实现：把"统一编号的请求"翻译成具体内核语义
 * ------------------------------------------------------------------ */

/* sys_exit - 进程退出。do_exit 正常路径下永不返回 */
static int
sys_exit(uint64_t arg[])
{
    int error_code = (int)arg[0];
    return do_exit(error_code);
}

/* sys_fork - 复制当前进程。
 * 关键点：新进程要继承"当前用户态现场"，所以把 trapframe 和它里面的
 * 用户栈指针一起交给 do_fork；copy_thread 会据此为子进程准备
 * "从 fork 返回 0" 的上下文。 */
static int
sys_fork(uint64_t arg[])
{
    struct trapframe *tf = current->tf;
    uintptr_t stack = tf->gpr.sp;
    return do_fork(0, stack, tf);
}

/* sys_wait - 等待子进程退出，并把退出码写回用户给的地址 */
static int
sys_wait(uint64_t arg[])
{
    int pid = (int)arg[0];
    int *store = (int *)arg[1];
    return do_wait(pid, store);
}

/* sys_exec - 用新的用户程序替换当前进程映像 */
static int
sys_exec(uint64_t arg[])
{
    const char *name = (const char *)arg[0];
    size_t len = (size_t)arg[1];
    unsigned char *binary = (unsigned char *)arg[2];
    size_t size = (size_t)arg[3];
    return do_execve(name, len, binary, size);
}

/* sys_yield - 主动让出 CPU：置重调度标志，返回用户态后立刻被调度 */
static int
sys_yield(uint64_t arg[])
{
    return do_yield();
}

/* sys_kill - 终止指定 pid 的进程 */
static int
sys_kill(uint64_t arg[])
{
    int pid = (int)arg[0];
    return do_kill(pid);
}

/* sys_getpid - 取当前进程号 */
static int
sys_getpid(uint64_t arg[])
{
    return current->pid;
}

/* sys_putc - 用户态唯一的输出手段：用户库 cprintf 最终走到这里。
 * 用户态没有权限直接访问串口，只能请内核代劳。 */
static int
sys_putc(uint64_t arg[])
{
    int c = (int)arg[0];
    cputchar(c);
    return 0;
}

/* sys_pgdir - 打印当前进程的页目录/页表，便于调试地址空间 */
static int
sys_pgdir(uint64_t arg[])
{
    print_pgdir();
    return 0;
}
