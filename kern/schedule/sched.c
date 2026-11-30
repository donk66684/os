#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <assert.h>

void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//lab4 2412891 请补充你在lab4中的代码
/* ==================================================================
 * LAB4 功能模块三（下半）：FIFO / Round-Robin 进程调度（由 2412891 完成）
 * ==================================================================
 * 调度器只做一件事：在 proc_list 上按环状顺序找到下一个 PROC_RUNNABLE
 * 的进程，然后交给 proc_run() 去完成真正的切换。
 * lab5 里用户进程和内核线程共用这一套调度逻辑，没有任何改动。
 *
 * 为什么查找起点要分两种情况？
 *   1) 当前是 idleproc：idleproc 永远挂在链表的特殊位置，所以从链表头
 *      开始找，保证所有线程机会均等；
 *   2) 当前是普通进程：从"当前进程的下一个位置"开始找，形成
 *      Round-Robin 轮转，避免某个进程长期霸占 CPU；
 *   3) 一个可运行的都找不到：退回到 idleproc 保底，绝不能让 current 悬空。
 * ================================================================== */

void schedule(void)
{
    bool intr_flag;
    list_entry_t *le, *last;
    struct proc_struct *next = NULL;

    /* 选择下一个进程 + 切换必须是一个原子动作，先关中断 */
    local_intr_save(intr_flag);
    {
        /* 已经进入调度流程，清掉本次重调度请求 */
        current->need_resched = 0;

        /* 确定查找起点：idleproc 从链表头开始，其他进程从自身之后开始 */
        last = (current == idleproc) ? &proc_list : &(current->list_link);

        le = last;
        /* 在 proc_list 上环状扫描一圈，直到回到起点 */
        do
        {
            if ((le = list_next(le)) != &proc_list)
            {
                next = le2proc(le, list_link);
                if (next->state == PROC_RUNNABLE)
                {
                    /* 找到第一个就绪进程，立刻停止扫描（FIFO 语义） */
                    break;
                }
            }
        } while (le != last);

        /* 一圈下来没找到（或最后记下的那个不是就绪态），用 idleproc 保底 */
        if (next == NULL || next->state != PROC_RUNNABLE)
        {
            next = idleproc;
        }

        /* 统计该进程被调度到的次数 */
        next->runs++;

        /* 只有确实换人了才做真正的上下文切换 */
        if (next != current)
        {
            proc_run(next);
        }
    }
    /* 恢复中断使能状态 */
    local_intr_restore(intr_flag);
}
