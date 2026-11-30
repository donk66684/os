#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <clock.h>
#include <trap.h>
#include <riscv.h>
#include <stdio.h>
#include <assert.h>
#include <console.h>
#include <vmm.h>
#include <kdebug.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <sched.h>
#include <sync.h>
#include <sbi.h>

#define TICK_NUM 100

static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S */
void idt_init(void)
{
    extern void __alltraps(void);
    /* Set sscratch register to 0, indicating to exception vector that we are
     * presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps);
    /* Allow kernel to access user memory */
    set_csr(sstatus, SSTATUS_SUM);
}

/* trap_in_kernel - test if trap happened in kernel */
bool trap_in_kernel(struct trapframe *tf)
{
    return (tf->status & SSTATUS_SPP) != 0;
}

void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    // cprintf("trapframe at 0x%x\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

void print_regs(struct pushregs *gpr)
{
    cprintf("  zero     0x%08x\n", gpr->zero);
    cprintf("  ra       0x%08x\n", gpr->ra);
    cprintf("  sp       0x%08x\n", gpr->sp);
    cprintf("  gp       0x%08x\n", gpr->gp);
    cprintf("  tp       0x%08x\n", gpr->tp);
    cprintf("  t0       0x%08x\n", gpr->t0);
    cprintf("  t1       0x%08x\n", gpr->t1);
    cprintf("  t2       0x%08x\n", gpr->t2);
    cprintf("  s0       0x%08x\n", gpr->s0);
    cprintf("  s1       0x%08x\n", gpr->s1);
    cprintf("  a0       0x%08x\n", gpr->a0);
    cprintf("  a1       0x%08x\n", gpr->a1);
    cprintf("  a2       0x%08x\n", gpr->a2);
    cprintf("  a3       0x%08x\n", gpr->a3);
    cprintf("  a4       0x%08x\n", gpr->a4);
    cprintf("  a5       0x%08x\n", gpr->a5);
    cprintf("  a6       0x%08x\n", gpr->a6);
    cprintf("  a7       0x%08x\n", gpr->a7);
    cprintf("  s2       0x%08x\n", gpr->s2);
    cprintf("  s3       0x%08x\n", gpr->s3);
    cprintf("  s4       0x%08x\n", gpr->s4);
    cprintf("  s5       0x%08x\n", gpr->s5);
    cprintf("  s6       0x%08x\n", gpr->s6);
    cprintf("  s7       0x%08x\n", gpr->s7);
    cprintf("  s8       0x%08x\n", gpr->s8);
    cprintf("  s9       0x%08x\n", gpr->s9);
    cprintf("  s10      0x%08x\n", gpr->s10);
    cprintf("  s11      0x%08x\n", gpr->s11);
    cprintf("  t3       0x%08x\n", gpr->t3);
    cprintf("  t4       0x%08x\n", gpr->t4);
    cprintf("  t5       0x%08x\n", gpr->t5);
    cprintf("  t6       0x%08x\n", gpr->t6);
}

extern struct mm_struct *check_mm_struct;

//lab3 2412891 请补充你在lab3中的代码
/* ==================================================================
 * lab3 功能模块二：中断处理（实验三由 2412891 完成，lab5 沿用）
 * ==================================================================
 * scause 的最高位为 1 表示"中断"，低 SXLEN-1 位是中断编号。
 * 先抹掉最高位得到纯中断号，再按编号分派到具体处理逻辑。
 * ================================================================== */
void interrupt_handler(struct trapframe *tf)
{
    /* 左移再右移可清除最高位（interrupt 标志），得到中断编号。
     * 例：0x8000000000000005 -> 5 (IRQ_S_TIMER)。 */
    intptr_t cause = (intptr_t)((tf->cause << 1) >> 1);

    switch (cause)
    {
    case IRQ_S_TIMER:
        /* 时钟中断：
         *   1) 先设置下一次时钟事件，保证后续还能持续收到时钟中断；
         *   2) ticks 计数加一；
         *   3) 每满 TICK_NUM 次输出一行统计信息。 */
        clock_set_next_event();
        ticks++;
        if (ticks % TICK_NUM == 0)
        {
            print_ticks();
        }
        /* lab5 补充：时间片轮转。
         * lab3 的内核里所有代码都跑在内核态，抢占没有意义；但 lab5 出现了
         * 用户进程，一个"死循环且从不主动 yield"的用户程序会把 CPU 彻底占住
         * （user/spin.c 的子进程就是这种写法）。因此这里在每次时钟中断时
         * 置上重调度标志，让 trap() 在返回用户态之前调用 schedule()，
         * 把 CPU 轮转给其它就绪进程 —— 这也是父进程能再次运行并 kill 掉
         * 死循环子进程的前提。 */
        current->need_resched = 1;
        break;
    case IRQ_S_SOFT:
        /* 软件中断：本实验只做类型区分与提示输出。 */
        cprintf("Supervisor software interrupt\n");
        break;
    case IRQ_S_EXT:
        /* 外部中断：本实验只做类型区分与提示输出。 */
        cprintf("Supervisor external interrupt\n");
        break;
    default:
        /* 无法识别的中断：输出类型并打印完整 trapframe 以便调试。 */
        cprintf("Unknown interrupt: cause %d\n", (int)cause);
        print_trapframe(tf);
        break;
    }
}

//lab5 function1 2413740 update exception_handler
/* ==================================================================
 * lab5 功能模块一（内核侧）：系统调用与异常的统一出口 exception_handler
 * ==================================================================
 * 用户态通过 ecall 触发 CAUSE_USER_ECALL(8) 进入本函数，这是整条
 * "用户态 -> 内核态"链路的第一站：
 *
 *   用户库 syscall() 把 syscall 号放进 a0、参数放进 a1~a5，然后 ecall
 *        -> 硬件跳到 __alltraps，SAVE_ALL 把现场存成 trapframe
 *        -> trap() -> trap_dispatch -> 本函数
 *        -> epc += 4（跳过 ecall，否则返回后原地重来，死循环）
 *        -> syscall() 从 current->tf 取号分发，结果写回 tf->gpr.a0
 *        -> 返回 __trapret，RESTORE_ALL + sret 回到用户态
 *
 * 除了系统调用，本函数还负责其余同步异常：非法指令/断点按真实指令长度
 * 推进 epc 后继续执行；用户态访问非法地址（缺页）则直接终止该进程，
 * 不能让内核带着一个已经损坏的用户上下文继续跑。
 * ================================================================== */
/* instruction_len - 取得位于 @epc 处的指令长度（单位：字节）
 * RISC-V 指令低两位为 0b11 表示 32 位标准指令，其余为 16 位压缩指令。
 * 异常返回前必须按真实长度推进 epc，否则 sret 后会再次执行同一条指令。 */
static inline size_t instruction_len(uintptr_t epc)
{
    uint16_t inst = *(volatile uint16_t *)epc;
    return ((inst & 0x3) == 0x3) ? 4 : 2;
}

void exception_handler(struct trapframe *tf)
{
    switch (tf->cause)
    {
    case CAUSE_USER_ECALL:
        /* 用户态系统调用：关键点是"先推进 epc，再进内核服务"。
         * 若系统调用里发生调度或进程退出，返回后会走到别的进程，
         * 那时 epc 早已正确指向 ecall 的下一条指令。 */
        tf->epc += 4;
        syscall();
        break;

    case CAUSE_ILLEGAL_INSTRUCTION:
        /* 非法指令：打印出错地址，跳过这条指令继续执行 */
        cprintf("Illegal instruction at 0x%016llx\n",
                (unsigned long long)tf->epc);
        tf->epc += instruction_len(tf->epc);
        break;

    case CAUSE_BREAKPOINT:
        /* 断点：ebreak 可能是 2 字节压缩指令，不能固定加 4 */
        cprintf("Breakpoint at 0x%016llx\n",
                (unsigned long long)tf->epc);
        tf->epc += instruction_len(tf->epc);
        break;

    case CAUSE_FETCH_PAGE_FAULT:
    case CAUSE_LOAD_PAGE_FAULT:
    case CAUSE_STORE_PAGE_FAULT:
        /* 缺页：本实验的用户地址空间在 load_icode 里已经一次性建好，
         * 因此这里出现的缺页一定是"非法访问"（例如 faultread 读 0 地址、
         * testbss 写越界）。内核不能替它补页，直接终止该进程：
         * do_exit 会释放地址空间、变成僵尸态并让出 CPU，
         * 由父进程在 do_wait 里收尸。 */
        cprintf("Page fault at 0x%016llx, pid = %d\n",
                (unsigned long long)tf->tval, current->pid);
        do_exit(-E_KILLED);
        break;

    default:
        /* 其余异常：打印现场兜底。
         * 如果异常发生在用户态，进程上下文已经无法安全继续，直接杀掉。 */
        print_trapframe(tf);
        if (current != NULL && !trap_in_kernel(tf))
        {
            cprintf("unhandled exception, kill process %d.\n", current->pid);
            do_exit(-E_KILLED);
        }
        break;
    }
}


static inline void trap_dispatch(struct trapframe *tf)
{
    if ((intptr_t)tf->cause < 0)
    {
        // interrupts
        interrupt_handler(tf);
    }
    else
    {
        // exceptions
        exception_handler(tf);
    }
}

/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap() returns,
 * the code in kern/trap/trapentry.S restores the old CPU state saved in the
 * trapframe and then uses the iret instruction to return from the exception.
 * */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
    //    cputs("some trap");
    if (current == NULL)
    {
        trap_dispatch(tf);
    }
    else
    {
        struct trapframe *otf = current->tf;
        current->tf = tf;

        bool in_kernel = trap_in_kernel(tf);

        trap_dispatch(tf);

        current->tf = otf;
        if (!in_kernel)
        {
            if (current->flags & PF_EXITING)
            {
                do_exit(-E_KILLED);
            }
            if (current->need_resched)
            {
                schedule();
            }
        }
    }
}
