#include <assert.h>
#include <clock.h>
#include <console.h>
#include <defs.h>
#include <kdebug.h>
#include <memlayout.h>
#include <mmu.h>
#include <riscv.h>
#include <sbi.h>
#include <stdio.h>
#include <trap.h>

/* 每个统计周期包含的时钟中断次数：每 TICK_NUM 次时钟中断输出一行统计信息。
 * QEMU 下时钟频率为 10MHz、timebase 为 100000，故一个 tick = 10ms，
 * TICK_NUM 个 tick 恰好是 1 秒。 */
#define TICK_NUM 100

/* 累计输出多少次 ticks 统计信息后调用 SBI 关机接口。
 * 100 个统计周期约等于 100 秒，足以覆盖实验中的计时观察与自动评测。 */
#define SHUTDOWN_AFTER 100

/* print_ticks - 每个统计周期输出一次时钟计数
 *
 * 正常情况下只打印一行 "%d ticks"（其中数字就是 TICK_NUM）。
 * 如果定义了 DEBUG_GRADE，则额外输出 "End of Test." 并主动 panic，
 * 用于告诉实验框架"内核的时钟中断已经跑通"，之后不再继续运行。
 * */
static void print_ticks() {
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S
 *
 * 初始化 Trap 入口：
 *   1) 把 sscratch 清 0。约定"Trap 发生前若处于 S 模式，则 sscratch 为 0"，
 *      这样嵌套 Trap 时可以据此判断现场来自内核态而不是用户态；
 *   2) 把 __alltraps 的地址写入 stvec。该地址四字节对齐（.align(2)），
 *      低两位为 0，因此是 Direct 模式——所有 Trap 都先跳到同一个入口，
 *      再由 C 语言的 trap() 按 scause 分发。
 * */
void idt_init(void) {

    extern void __alltraps(void);
    /* Set sup0 scratch register to 0, indicating to exception vector
       that we are presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps);
}

/* trap_in_kernel - test if trap happened in kernel
 *
 * sstatus.SPP 记录 Trap 发生前的特权级：1 表示来自 S 模式（内核态），
 * 0 表示来自 U 模式。本实验的执行流一直在 S 模式，因此该函数恒为 true。
 * */
bool trap_in_kernel(struct trapframe *tf) {
    return (tf->status & SSTATUS_SPP) != 0;
}

/* print_trapframe - 打印完整 Trap 现场，作为异常/中断的兜底与调试手段
 *
 * 输出顺序：trapframe 地址 -> 32 个通用寄存器 -> 4 个关键 CSR。
 * 其中 cause 就是 scause，是判断"这是哪一类 Trap"的直接依据；
 * 遇到未具体处理的异常或无法识别的中断时，它能把现场完整保留下来。
 * */
void print_trapframe(struct trapframe *tf) {
    cprintf("trapframe at %p\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  badvaddr 0x%08x\n", tf->badvaddr);
    cprintf("  cause    0x%08x\n", tf->cause);
}

/* print_regs - 逐个打印 32 个通用寄存器
 *
 * 按 RISC-V 的 ABI 名称（zero/ra/sp/.../t6）输出，
 * 便于和汇编代码、反汇编结果一一对照，定位上下文保存/恢复的问题。
 * */
void print_regs(struct pushregs *gpr) {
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

//lab3 function2 2412891
/* *
 * instruction_len - 取得位于 @epc 处的指令长度（单位：字节）
 * @epc: 触发异常/断点的指令地址（即 tf->epc）
 *
 * RISC-V 指令的低两位编码了指令长度：0b11 表示 32 位标准指令，
 * 其余取值表示 16 位压缩（RVC）指令。异常处理返回前必须按真实长度
 * 推进 tf->epc，否则 sret 后会再次执行同一条异常指令，形成异常死循环。
 * */
static inline size_t instruction_len(uintptr_t epc) {
    /* 只需读取低 16 位即可判断长度；epc 至少按 2 字节对齐，读取是安全的。 */
    uint16_t inst = *(volatile uint16_t *)epc;
    return ((inst & 0x3) == 0x3) ? 4 : 2;
}

/* *
 * interrupt_handler - 处理异步中断
 * @tf: 陷入时保存的 trapframe
 *
 * scause 的最高位为 1 表示"中断"，低 SXLEN-1 位是中断编号。
 * 先抹掉最高位得到纯中断号，再按编号分派到具体处理逻辑。
 * */
void interrupt_handler(struct trapframe *tf) {
    /* 左移再右移可清除最高位（interrupt 标志），得到中断编号。
     * 例：0x8000000000000005 -> 5 (IRQ_S_TIMER)。 */
    intptr_t cause = (intptr_t)((tf->cause << 1) >> 1);

    switch (cause) {
    case IRQ_S_TIMER:
        /* 时钟中断：
         *   1) 先设置下一次时钟事件，保证后续还能持续收到时钟中断；
         *   2) ticks 计数加一；
         *   3) 每满 TICK_NUM 次输出一行统计信息，
         *      累计输出达到 SHUTDOWN_AFTER 次后调用 SBI 关机。 */
        clock_set_next_event();
        ticks++;
        if (ticks % TICK_NUM == 0) {
            print_ticks();
            if (ticks / TICK_NUM >= SHUTDOWN_AFTER) {
                sbi_shutdown();
            }
        }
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

/* *
 * exception_handler - 处理同步异常
 * @tf: 陷入时保存的 trapframe
 *
 * scause 的最高位为 0 表示"异常"，低 SXLEN-1 位是异常编号。
 * 本实验要求具体处理非法指令与断点两类异常，其余异常仅做兜底打印。
 * */
void exception_handler(struct trapframe *tf) {
    switch (tf->cause) {
    case CAUSE_ILLEGAL_INSTRUCTION:
        /* 非法指令异常：打印出错指令地址，并按指令真实长度推进 epc，
         * 使 sret 返回后跳过这条非法指令，而不是反复触发同一异常。 */
        cprintf("Illegal instruction at 0x%016llx\n",
                (unsigned long long)tf->epc);
        tf->epc += instruction_len(tf->epc);
        break;
    case CAUSE_BREAKPOINT:
        /* 断点异常：打印断点地址，同样按指令长度推进 epc 后继续执行。
         * 注意 ebreak 可能被汇编成 16 位压缩指令，不能固定加 4。 */
        cprintf("Breakpoint at 0x%016llx\n",
                (unsigned long long)tf->epc);
        tf->epc += instruction_len(tf->epc);
        break;
    default:
        /* 其余异常本实验不要求具体恢复逻辑，统一用 print_trapframe 兜底。 */
        print_trapframe(tf);
        break;
    }
}


/* trap_dispatch - 按 scause 分发 Trap
 *
 * scause 最高位为 1 表示"中断"（异步事件，如时钟中断），
 * 最高位为 0 表示"异常"（同步事件，如非法指令、断点）。
 * 这里把 cause 转成有符号数再判断是否小于 0，等价于判断最高位。
 * */
static inline void trap_dispatch(struct trapframe *tf) {
    if ((intptr_t)tf->cause < 0) {
        // interrupts（中断：异步，交给 interrupt_handler）
        interrupt_handler(tf);
    } else {
        // exceptions（异常：同步，交给 exception_handler）
        exception_handler(tf);
    }
}

/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap()
 * returns,
 * the code in kern/trap/trapentry.S restores the old CPU state saved in the
 * trapframe and then uses the iret instruction to return from the exception.
 *
 * Trap 的 C 语言入口：由 __alltraps 在保存上下文后调用，
 * 参数 tf 指向内核栈上的 trapframe。本函数只负责分发；
 * 返回后 __alltraps 会进入 __trapret，由 RESTORE_ALL 恢复现场并执行 sret。
 * */
void trap(struct trapframe *tf) {
    // dispatch based on what type of trap occurred
    trap_dispatch(tf);
}
