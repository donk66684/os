#include <clock.h>
#include <console.h>
#include <defs.h>
#include <intr.h>
#include <kdebug.h>
#include <kmonitor.h>
#include <pmm.h>
#include <stdio.h>
#include <string.h>
#include <trap.h>
#include <dtb.h>

int kern_init(void) __attribute__((noreturn));
void grade_backtrace(void);

/* kern_init - 内核初始化总入口（由 kern/init/entry.S 的 kern_entry 跳转而来）
 *
 * 初始化顺序对中断系统很关键：
 *   1) memset 清零 BSS，保证全局变量初值为 0；
 *   2) dtb_init 解析设备树，取得物理内存范围（必须在 BSS 清零之后、
 *      且在任何依赖 pages 数组的初始化之前完成）；
 *   3) cons_init 初始化控制台，之后的 cprintf 才能输出；
 *   4) idt_init 设置 stvec = __alltraps，建立 Trap 入口；
 *   5) pmm_init 建立物理页管理（内部会调用 page_init）；
 *   6) 再次 idt_init，确保 pmm 初始化过程没有破坏 stvec；
 *   7) clock_init 使能 S 模式定时器中断，并设置第一个时钟事件；
 *   8) intr_enable 打开 sstatus.SIE，此后时钟中断才会真正到来。
 * 最后内核进入 while(1) 空转，等待中断驱动后续逻辑。
 * */
int kern_init(void) {
    extern char edata[], end[];
    // 先清零 BSS，再读取并保存 DTB 的内存信息，避免被清零覆盖（为了解释变化 正式上传时我觉得应该删去这句话）
    memset(edata, 0, end - edata);
    dtb_init();       // 解析 DTB，保存物理内存 base/size，供 page_init 使用
    cons_init();      // init the console
    const char *message = "(THU.CST) os is loading ...\0";
    //cprintf("%s\n\n", message);
    cputs(message);

    print_kerninfo();

    // grade_backtrace();
    idt_init();       // 设置 stvec，所有 Trap 都跳到 __alltraps

    pmm_init();       // init physical memory management

    idt_init();       // 再次设置，确保 Trap 入口在 pmm 初始化后仍然有效

    clock_init();     // 使能定时器中断并设置第一个时钟事件
    intr_enable();    // 打开 sstatus.SIE，允许中断到来

    /* do nothing */
    while (1)
        ;
}

void __attribute__((noinline))
grade_backtrace2(int arg0, int arg1, int arg2, int arg3) {
    mon_backtrace(0, NULL, NULL);
}

void __attribute__((noinline)) grade_backtrace1(int arg0, int arg1) {
    grade_backtrace2(arg0, (uintptr_t)&arg0, arg1, (uintptr_t)&arg1);
}

void __attribute__((noinline)) grade_backtrace0(int arg0, int arg1, int arg2) {
    grade_backtrace1(arg0, arg2);
}

void grade_backtrace(void) { grade_backtrace0(0, (uintptr_t)kern_init, 0xffff0000); }

