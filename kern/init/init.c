#include <defs.h>
#include <stdio.h>
#include <string.h>
#include <console.h>
#include <kdebug.h>
#include <picirq.h>
#include <trap.h>
#include <clock.h>
#include <intr.h>
#include <pmm.h>
#include <vmm.h>
#include <proc.h>
#include <kmonitor.h>
#include <dtb.h>

int kern_init(void) __attribute__((noreturn));
void grade_backtrace(void);

/* kern_init - 内核初始化总入口（由 kern/init/entry.S 的 kern_entry 跳转而来）
 *
 * 注意：进入本函数时 Sv39 的大页（Giga Page）映射已经由 entry.S 建好并写进了 satp，
 * sp 也已经指向 bootstacktop，所以这里可以直接用虚拟地址跑 C 代码。
 *
 * 初始化顺序（Lab4 相对 Lab3 多出了 vmm_init 与 proc_init）：
 *   1) memset 清零 BSS，保证全局变量初值为 0；
 *   2) dtb_init：解析设备树拿到物理内存范围（必须在 BSS 清零之后、
 *      且在任何依赖 pages 数组的初始化之前）；
 *   3) cons_init：之后 cprintf 才能输出；
 *   4) pmm_init：建立物理页管理 + 页目录/页表（内部含 page_init、
 *      check_pgdir、check_boot_pgdir、kmalloc_init）；
 *   5) pic_init / idt_init：设置中断控制器，并把 stvec 指向 __alltraps；
 *   6) vmm_init：建立 VMA/MM 管理结构并自检；
 *   7) proc_init：创建 idleproc 与 initproc，把 current 指向 idleproc；
 *   8) clock_init / intr_enable：使能 S 模式定时器中断并打开全局中断；
 *   9) cpu_idle：idleproc 的主循环，它会立刻发现 need_resched=1 并触发
 *      第一次 schedule()，从而把 CPU 交给 initproc。
 *
 * 本函数被声明为 noreturn：正常路径下永远在 cpu_idle 里循环。 */
int kern_init(void)
{
    extern char edata[], end[];
    /* 先清零 BSS，再读取 DTB 的内存信息，避免被清零覆盖 */
    memset(edata, 0, end - edata);
    dtb_init();
    cons_init(); // init the console

    const char *message = "(THU.CST) os is loading ...";
    cprintf("%s\n\n", message);

    print_kerninfo();

    // grade_backtrace();

    pmm_init(); // init physical memory management

    pic_init(); // init interrupt controller
    idt_init(); // init interrupt descriptor table

    vmm_init();  // init virtual memory management
    proc_init(); // init process table

    clock_init();  // init clock interrupt
    intr_enable(); // enable irq interrupt

    cpu_idle(); // run idle process
}

static void
lab1_print_cur_status(void)
{
    static int round = 0;
    round++;
}
