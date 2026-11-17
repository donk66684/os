#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}


// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}


// do_exit - called by sys_exit
//   1. call exit_mmap & put_pgdir & mm_destroy to free the almost all memory space of process
//   2. set process' state as PROC_ZOMBIE, then call wakeup_proc(parent) to ask parent reclaim itself.
//   3. call scheduler to switch to other process
int do_exit(int error_code)
{
    panic("process exit!!.\n");
}

// init_main - the second kernel thread used to create user_main kernel threads
static int
init_main(void *arg)
{
    cprintf("this initproc, pid = %d, name = \"%s\"\n", current->pid, get_proc_name(current));
    cprintf("To U: \"%s\".\n", (const char *)arg);
    cprintf("To U: \"en.., Bye, Bye. :)\"\n");
    return 0;
}

//LAB4 function2 2413740
/* ==================================================================
 * LAB4 功能模块二：进程创建及初始化（由 2413740 完成）
 * ==================================================================
 * 这一模块负责把内核从"已经能跑内核代码"推进到"已经能创建并登记多个
 * 内核线程"。
 *
 * 两条创建路径：
 *   1) idleproc：不是 fork 出来的，而是直接把"从 kern_init 执行到现在"
 *      这个既有执行现场包装成 PCB —— 所以它的 pid=0、kstack=bootstack、
 *      tf=NULL，特殊含义都在这里；
 *   2) initproc：走 kernel_thread -> do_fork -> copy_thread 这条通用路径，
 *      这也是后续实验创建用户进程时沿用的路径。
 * ================================================================== */

/* alloc_proc - 申请并初始化一个干净的进程控制块
 * @return: 成功返回 PCB 指针，失败（kmalloc 无内存）返回 NULL
 *
 * 原则：把 PCB 置成"绝对安全"的空白状态，所有字段都要显式初始化，
 * 绝不能依赖 kmalloc 返回的内存内容。 */
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc != NULL)
    {
        /* 刚创建、尚未进入调度 */
        proc->state = PROC_UNINIT;
        /* pid = -1 表示"身份还没分配"，真正的 pid 在 do_fork 里领 */
        proc->pid = -1;
        proc->runs = 0;
        proc->kstack = 0;
        proc->need_resched = 0;
        proc->parent = NULL;
        /* 内核线程不拥有用户地址空间，mm 必须为 NULL */
        proc->mm = NULL;
        /* context 必须清零：idleproc 的 context 就靠这里得到 ra == 0 */
        memset(&(proc->context), 0, sizeof(struct context));
        proc->tf = NULL;
        /* 内核线程共享内核页表，所以页目录基址直接指向 boot_pgdir_pa */
        proc->pgdir = boot_pgdir_pa;
        proc->flags = 0;
        memset(proc->name, 0, PROC_NAME_LEN);
    }
    return proc;
}

/* copy_mm - 处理地址空间（本实验只是占位）
 * @clone_flags: 克隆标志（CLONE_VM 表示共享地址空间）
 * @proc:        新建的进程控制块
 * @return:      0 表示成功
 *
 * 当前阶段创建的都是内核线程：它们共享内核地址空间，current->mm 本来就是
 * NULL，因此这里不做任何复制，只需要把 proc->mm 明确置为 NULL。
 * 保留完整的函数形态，是为了让后续实验（用户进程）能直接在这里扩展。 */
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    /* 内核线程没有用户态地址空间可复制 */
    assert(current->mm == NULL);
    proc->mm = NULL;
    return 0;
}

/* copy_thread - 为新线程准备"第一次运行"所需的现场
 * @proc: 新进程控制块（此时 kstack 已就绪）
 * @esp:  新线程的栈指针（为 0 表示使用内核栈顶的 trapframe）
 * @tf:   父进程/模板 trapframe
 *
 * 关键设计：
 *   - trapframe 放在新线程自己内核栈的栈顶（向下增长，所以要减去结构体大小）；
 *   - 把 a0 置 0：这是 fork 的返回值，子进程看到的是 0；
 *   - context.ra 指向 forkret，context.sp 指向 trapframe。于是 switch_to
 *     切到该线程时，ret 会跳到 forkret -> forkrets -> __trapret，
 *     最终由 __trapret 从 trapframe 恢复寄存器并 sret 到 tf->epc。
 *     而 kernel_thread 已经把 tf->epc 设成 kernel_thread_entry，
 *     这就接上了"新线程首次运行"的完整链路。 */
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    /* 在 2 页内核栈的顶部划出 sizeof(struct trapframe) 的空间 */
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *(proc->tf) = *tf;

    /* a0 是 fork 的返回值：子进程返回 0 */
    proc->tf->gpr.a0 = 0;
    /* esp 为 0 时用 trapframe 自身的地址当栈（内核线程首次运行的约定） */
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)proc->tf : esp;

    /* 第一次被 switch_to 切进来时，ret 会跳到 forkret */
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)(proc->tf);
}

/* kernel_thread - 把一个普通函数包装成内核线程
 * @fn:          线程要执行的函数
 * @arg:         传给 fn 的参数
 * @clone_flags: 克隆标志（内部总会再 OR 上 CLONE_VM）
 * @return:      新线程 pid（>0）或负错误码
 *
 * 做法：在栈上构造一个"临时中断帧模板"，把 fn 放进 s0、arg 放进 s1，
 * 把 epc 指向 kernel_thread_entry，然后交给 do_fork 走通用创建流程。
 * kernel_thread_entry 会执行 move a0, s1; jalr s0，即调用 fn(arg)。 */
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    /* 模板必须清零，避免把栈上的垃圾值带进新线程的现场 */
    memset(&tf, 0, sizeof(struct trapframe));

    /* kernel_thread_entry 从 s1 取参数、从 s0 取函数入口 */
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;

    /* status 的三个位：
     *   SPP  = 1 -> sret 之后回到 S 模式（内核态）执行；
     *   SPIE = 1 -> sret 之后 sstatus.SIE 被置 1，即允许中断；
     *   SIE  = 0 -> 恢复现场这一刻先不要被打断，等 sret 原子地开中断。
     * 这正是"回到内核线程后中断正常打开"的正确写法。 */
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;

    /* 新线程的第一次 sret 从这里开始执行 */
    tf.epc = (uintptr_t)kernel_thread_entry;

    /* 内核线程一定共享内核地址空间，所以强制带上 CLONE_VM */
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}

/* do_fork - 创建新线程/进程的统一入口
 * @clone_flags: 克隆标志
 * @stack:       用户栈指针（内核线程传 0）
 * @tf:          模板 trapframe
 * @return:      新线程 pid（>0）或负错误码
 *
 * 七步：分配 PCB -> 分配内核栈 -> 处理地址空间 -> 布置现场 ->
 *       登记进链表/哈希表 -> 置为就绪 -> 返回 pid。
 * 前四步中任何一步失败，都必须把已经占用的资源按相反顺序释放干净。 */
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;

    /* 进程数上限保护 */
    if (nr_process >= MAX_PROCESS)
    {
        goto fork_out;
    }
    ret = -E_NO_MEM;

    /* (1) 分配并初始化 PCB */
    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }
    /* 新线程的父进程就是当前线程 */
    proc->parent = current;

    /* (2) 分配 2 页内核栈 */
    if (setup_kstack(proc) != 0)
    {
        goto bad_fork_cleanup_proc;
    }
    /* (3) 地址空间处理（本实验仅占位） */
    if (copy_mm(clone_flags, proc) != 0)
    {
        goto bad_fork_cleanup_kstack;
    }
    /* (4) 布置中断帧与上下文，决定新线程第一次从哪里开始跑 */
    copy_thread(proc, stack, tf);

    /* (5) 领 pid 并登记进全局结构。
     *     pid 分配、哈希表插入、链表挂接、计数递增必须是一个原子动作，
     *     否则中断里来的调度器可能看到一个"半登记"的 PCB。 */
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        list_add(&proc_list, &(proc->list_link));
        nr_process++;
    }
    local_intr_restore(intr_flag);

    /* (6) 置为就绪态，此后调度器就可能选中它 */
    wakeup_proc(proc);

    /* (7) 返回值就是新线程 id */
    ret = proc->pid;

fork_out:
    return ret;

/* 失败路径：按申请顺序的逆序回收资源 */
bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}

/* proc_init - 初始化进程管理子系统，创建 idleproc 与 initproc
 *
 * 执行完后系统里一定存在两个关键线程：
 *   idleproc：pid=0，复用当前执行现场，kstack 就是启动用的 bootstack；
 *   initproc：pid=1，由 kernel_thread 创建，将来被调度执行 init_main。
 * 同时把 current 指向 idleproc，让"当前线程"从此刻起有意义。 */
void
proc_init(void)
{
    int i;

    /* 初始化线性进程链表与 pid 哈希表 */
    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }

    /* ---------- 创建第 0 个内核线程 idleproc ---------- */
    if ((idleproc = alloc_proc()) == NULL)
    {
        panic("cannot alloc idleproc.\n");
    }
    idleproc->pid = 0;                  /* 内核线程 0 的固定身份 */
    idleproc->state = PROC_RUNNABLE;    /* 它现在就在 CPU 上跑 */
    idleproc->kstack = (uintptr_t)bootstack; /* 复用启动阶段的栈 */
    idleproc->need_resched = 1;         /* 尽快让出 CPU 给 initproc */
    set_proc_name(idleproc, "idle");
    nr_process++;
    current = idleproc;                 /* 当前执行现场就是 idleproc */

    /* ---------- 创建第 1 个内核线程 initproc ---------- */
    /* 通过通用创建路径创建，入口是 init_main，参数是下面这句问候语 */
    int pid = kernel_thread(init_main, "Hello world!!", 0);
    if (pid <= 0)
    {
        panic("create init_main failed.\n");
    }
    initproc = find_proc(pid);
    set_proc_name(initproc, "init");

    assert(idleproc != NULL && idleproc->pid == 0);
    assert(initproc != NULL && initproc->pid == 1);
}



//LAB4 function3 2413740
/* ==================================================================
 * LAB4 功能模块三（上半）：空闲线程与进程切换（由 2413740 完成）
 * ==================================================================
 * 调度被拆成三层，各管一件事：
 *   cpu_idle  -> 空闲线程主体，只在 need_resched 时让出 CPU（调度点）；
 *   schedule  -> 选下一个 PROC_RUNNABLE 线程（见 kern/schedule/sched.c）；
 *   proc_run  -> 真正切换 current / satp / 执行现场；
 *   switch_to -> 最底层只做被调用者保存寄存器的存取（见 switch.S）。
 * ================================================================== */

/* cpu_idle - idleproc 的执行主体
 *
 * 当系统里没有别的可运行线程时，就由 idleproc 在这个循环里空转。
 * 只要 need_resched 被置位（第一次是 proc_init 置的，之后由调度器/
 * 其他代码置位），就调用 schedule() 让出 CPU。
 * 本函数被声明为 noreturn：它正常路径下永远不返回。 */
void
cpu_idle(void)
{
    while (1)
    {
        /* 有调度请求就让出 CPU；没有就继续在这里转 */
        if (current->need_resched)
        {
            schedule();
        }
    }
}

/* proc_run - 切换到指定线程并让它真正占住 CPU
 * @proc: 即将运行的线程
 *
 * 整个过程必须原子（屏蔽中断），否则可能出现
 * "current 已经改了、页表还没切"这类不一致，被中断打断后会崩。
 * 注意三点：
 *   1) satp 必须按 Sv39 的方式构造：MODE(8) << 60 | (pgdir >> 12)。
 *      libs/riscv.h 里的 lsatp() 是 Sv32 遗留写法，无法表达 Sv39，本实验不可用；
 *   2) 换成新的页表根之后要 flush TLB，否则会命中旧地址翻译；
 *   3) switch_to 只做寄存器现场迁移，不参与任何调度策略判断。 */
void
proc_run(struct proc_struct *proc)
{
    if (proc != current)
    {
        bool intr_flag;
        struct proc_struct *prev = current, *next = proc;

        /* 进入临界区：切换过程中不能被中断打断 */
        local_intr_save(intr_flag);
        {
            /* 先改 current：此后所有"当前线程"相关逻辑都指向新线程 */
            current = proc;

            /* 切换页表（satp = Sv39 模式 | 页目录物理页号） */
            write_csr(satp, 0x8000000000000000 | (next->pgdir >> RISCV_PGSHIFT));
            /* 页表根换了，旧的地址翻译必须整体失效 */
            flush_tlb();

            /* 保存 prev 的现场、恢复 next 的现场。
             * 对 next 而言这是它第一次被切进来时，ret 会跳到 forkret，
             * 从而走 forkrets -> __trapret 恢复到 trapframe 描述的状态。 */
            switch_to(&(prev->context), &(next->context));
        }
        /* 退出临界区：恢复中断使能状态 */
        local_intr_restore(intr_flag);
    }
}

