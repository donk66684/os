#ifndef __KERN_MM_BEST_FIT_PMM_H__
#define  __KERN_MM_BEST_FIT_PMM_H__

/* ==================================================================
 * lab2 扩展练习：best-fit 连续物理内存分配管理器（由 2412891 完成）
 * ==================================================================
 * 说明：实验四的骨架里 default_pmm.c 直接保留了 best_fit_check()，
 * 也就是把"best-fit"当成了默认分配策略，因此算法的具体实现放在
 * default_pmm.c 中（default_alloc_pages 遍历整条空闲链挑最小可用块）。
 *
 * 本头文件沿袭实验二的命名，用来导出与之等价的 best_fit_pmm_manager
 * 实例；它和 default_pmm_manager 共用同一组分配函数，行为完全一致，
 * 只是便于按名字取用（例如自己写测试时手动切换 pmm_manager）。
 * ================================================================== */

#include <pmm.h>

extern const struct pmm_manager best_fit_pmm_manager;

#endif /* ! __KERN_MM_BEST_FIT_PMM_H__ */
