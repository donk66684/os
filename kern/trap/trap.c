#include <assert.h>
#include <clock.h>
#include <console.h>
#include <defs.h>
#include <kdebug.h>
#include <memlayout.h>
#include <mmu.h>
#include <riscv.h>
#include <stdio.h>
#include <trap.h>
#include <vmm.h>

#define TICK_NUM 100

static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S
 */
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

void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  badvaddr 0x%08x\n", tf->badvaddr);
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

//lab3 2413740 请补充你在lab3中的代码
/* ==================================================================
 * lab3 功能模块二：Trap 的 C 语言处理（实验三由 2413740 完成）
 * ==================================================================
 * scause 的最高位是"中断/异常"标志：
 *   bit63 = 1 -> 异步中断（interrupt），如时钟中断；
 *   bit63 = 0 -> 同步异常（exception），如非法指令、断点。
 * trap() 负责按这一位分流，本段代码补上两个真正的处理函数。
 * ================================================================== */

/* instruction_len - 取出 @epc 处指令的真实长度（2 或 4 字节）
 * @epc: 触发异常的那条指令地址
 *
 * RISC-V 指令低两位 == 0b11 表示 32 位标准指令，其余表示 16 位压缩（RVC）指令。
 * 异常处理返回前必须按真实长度推进 sepc，否则 sret 之后会再次执行同一条
 * 出错指令，形成"异常 -> 返回 -> 又异常"的死循环。
 * 本工程打开了压缩指令（工具链默认 -march 含 C 扩展），所以不能固定加 4。 */
static inline size_t
instruction_len(uintptr_t epc)
{
    /* epc 至少按 2 字节对齐，读低 16 位判断长度是安全的 */
    uint16_t inst = *(volatile uint16_t *)epc;
    return ((inst & 0x3) == 0x3) ? 4 : 2;
}

/* interrupt_handler - 处理异步中断
 * @tf: 陷入时保存的 trapframe
 *
 * 先用"左移再右移"清掉 scause 的最高位（中断标志），得到纯中断号，
 * 再按中断号分派。 */
void interrupt_handler(struct trapframe *tf)
{
    /* 例：0x8000000000000005 -> 5 (IRQ_S_TIMER) */
    intptr_t cause = (intptr_t)((tf->cause << 1) >> 1);

    switch (cause)
    {
    case IRQ_S_TIMER:
        /* 时钟中断：
         *   1) 先安排下一次时钟事件，保证中断能持续到来；
         *   2) ticks 计数加一（ticks 定义在 kern/driver/clock.c）；
         *   3) 每满 TICK_NUM 次打印一行 "100 ticks"。
         * 在实验四里，时钟中断同时也是"潜在调度点"的来源：一个长时间
         * 占用 CPU 的线程会被它打断，从而有机会让出 CPU。 */
        clock_set_next_event();
        ticks++;
        if (ticks % TICK_NUM == 0)
        {
            print_ticks();
        }
        break;
    case IRQ_S_SOFT:
        /* 软件中断：本实验只做类型区分与提示输出 */
        cprintf("Supervisor software interrupt\n");
        break;
    case IRQ_S_EXT:
        /* 外部中断：本实验只做类型区分与提示输出 */
        cprintf("Supervisor external interrupt\n");
        break;
    default:
        /* 无法识别的中断：打印类型并 dump 完整 trapframe 便于调试 */
        cprintf("Unknown interrupt: cause %d\n", (int)cause);
        print_trapframe(tf);
        break;
    }
}

/* exception_handler - 处理同步异常
 * @tf: 陷入时保存的 trapframe
 *
 * 本实验要求具体处理"非法指令"和"断点"两类异常，其余异常仅做兜底打印。 */
void exception_handler(struct trapframe *tf)
{
    switch (tf->cause)
    {
    case CAUSE_ILLEGAL_INSTRUCTION:
        /* 非法指令：打印出错地址，并按指令真实长度推进 epc，
         * 使 sret 返回后跳过这条指令而不是反复触发同一异常。 */
        cprintf("Illegal instruction at 0x%016llx\n",
                (unsigned long long)tf->epc);
        tf->epc += instruction_len(tf->epc);
        break;
    case CAUSE_BREAKPOINT:
        /* 断点（ebreak）：同样按指令长度推进 epc。
         * 注意 ebreak 可能被汇编成 16 位的 c.ebreak，不能固定加 4。 */
        cprintf("Breakpoint at 0x%016llx\n",
                (unsigned long long)tf->epc);
        tf->epc += instruction_len(tf->epc);
        break;
    default:
        /* 其余异常本实验不要求恢复逻辑，统一用 print_trapframe 兜底 */
        print_trapframe(tf);
        break;
    }
}




/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap()
 * returns,
 * the code in kern/trap/trapentry.S restores the old CPU state saved in the
 * trapframe and then uses the iret instruction to return from the exception.
 * */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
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
