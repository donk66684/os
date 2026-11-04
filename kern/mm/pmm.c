#include <default_pmm.h>
#include <best_fit_pmm.h>
#include <defs.h>
#include <error.h>
#include <memlayout.h>
#include <mmu.h>
#include <pmm.h>
#include <sbi.h>
#include <stdio.h>
#include <string.h>
#include <../sync/sync.h>
#include <riscv.h>
#include <dtb.h>

// virtual address of physical page array
struct Page *pages;
// amount of physical memory (in pages)
size_t npage = 0;
// the kernel image is mapped at VA=KERNBASE and PA=info.base
uint64_t va_pa_offset;
// memory starts at 0x80000000 in RISC-V
// DRAM_BASE defined in riscv.h as 0x80000000
const size_t nbase = DRAM_BASE / PGSIZE;

// virtual address of boot-time page directory
uintptr_t *satp_virtual = NULL;
// physical address of boot-time page directory
uintptr_t satp_physical;

// physical memory management
const struct pmm_manager *pmm_manager;


static void check_alloc_page(void);

// init_pmm_manager - initialize a pmm_manager instance
static void init_pmm_manager(void) {
    pmm_manager = &default_pmm_manager;
    cprintf("memory management: %s\n", pmm_manager->name);
    pmm_manager->init();
}

// init_memmap - call pmm->init_memmap to build Page struct for free memory
static void init_memmap(struct Page *base, size_t n) {
    pmm_manager->init_memmap(base, n);
}

// alloc_pages - call pmm->alloc_pages to allocate a continuous n*PAGESIZE
// memory
struct Page *alloc_pages(size_t n) {
    struct Page *page = NULL;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        page = pmm_manager->alloc_pages(n);
    }
    local_intr_restore(intr_flag);
    return page;
}

// free_pages - call pmm->free_pages to free a continuous n*PAGESIZE memory
void free_pages(struct Page *base, size_t n) {
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        pmm_manager->free_pages(base, n);
    }
    local_intr_restore(intr_flag);
}

// nr_free_pages - call pmm->nr_free_pages to get the size (nr*PAGESIZE)
// of current free memory
size_t nr_free_pages(void) {
    size_t ret;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        ret = pmm_manager->nr_free_pages();
    }
    local_intr_restore(intr_flag);
    return ret;
}

//lab2 请补充你在lab2中的代码
/* lab2 任务一：物理内存初始化（实验二由 2412891 完成，实验三原样沿用）
 *
 * 根据设备树发现物理内存范围，并把未被 OpenSBI、内核镜像和 Page 数组占用的
 * 部分建立为初始空闲区。
 * */
static void page_init(void) {
    extern char end[];

    /* DTB 描述的是物理地址范围，而不是虚拟地址。 */
    uint64_t mem_base = get_memory_base();
    uint64_t mem_size = get_memory_size();
    if (mem_base == 0 || mem_size == 0 ||
        mem_size > (~(uint64_t)0 - mem_base)) {
        panic("invalid physical memory range from device tree");
    }

    uint64_t mem_end = mem_base + mem_size;
    if (mem_end <= mem_base || PPN(mem_end) <= nbase) {
        panic("physical memory range has no usable pages");
    }

    /* 直接映射关系：内核虚拟地址 KVA = 物理地址 PA + va_pa_offset。 */
    va_pa_offset = PHYSICAL_MEMORY_OFFSET;
    npage = PPN(mem_end);

    /*
     * 每个物理页对应一个 Page 描述符。描述符数组位于内核直接映射区域，
     * 因此自身也会占用物理页，必须在注册空闲区之前标记为保留。
     */
    pages = (struct Page *)ROUNDUP((uintptr_t)end, PGSIZE);
    size_t page_count = npage - nbase;
    for (size_t i = 0; i < page_count; i++) {
        pages[i].flags = 0;
        pages[i].property = 0;
        set_page_ref(&pages[i], 0);
        SetPageReserved(&pages[i]);
        list_init(&pages[i].page_link);
    }

    /* 同时排除内核镜像和描述符数组，防止它们进入空闲内存。 */
    uintptr_t kernel_end_pa = PADDR((uintptr_t)end);
    uintptr_t pages_end_pa = PADDR((uintptr_t)(pages + page_count));
    uintptr_t free_begin = ROUNDUP(kernel_end_pa > pages_end_pa
                                        ? kernel_end_pa : pages_end_pa,
                                    PGSIZE);
    if (free_begin < mem_base) {
        free_begin = ROUNDUP((uintptr_t)mem_base, PGSIZE);
    }
    uintptr_t free_end = ROUNDDOWN((uintptr_t)mem_end, PGSIZE);

    cprintf("physical memory map:\n");
    cprintf("  memory: 0x%016lx, [0x%016lx, 0x%016lx].\n",
            (unsigned long)mem_size, (unsigned long)mem_base,
            (unsigned long)(mem_end - 1));

    /* 只有完整且按页对齐的物理页框才能交给页面分配器。 */
    if (free_begin < free_end) {
        init_memmap(pa2page(free_begin), (free_end - free_begin) / PGSIZE);
    }
}

/* pmm_init - initialize the physical memory management */
void pmm_init(void) {
    // We need to alloc/free the physical memory (granularity is 4KB or other size).
    // So a framework of physical memory manager (struct pmm_manager)is defined in pmm.h
    // First we should init a physical memory manager(pmm) based on the framework.
    // Then pmm can alloc/free the physical memory.
    // Now the first_fit/best_fit/worst_fit/buddy_system pmm are available.
    init_pmm_manager();

    // detect physical memory space, reserve already used memory,
    // then use pmm->init_memmap to create free page list
    page_init();

    // use pmm->check to verify the correctness of the alloc/free function in a pmm
    check_alloc_page();

    extern char boot_page_table_sv39[];
    satp_virtual = (pte_t*)boot_page_table_sv39;
    satp_physical = PADDR(satp_virtual);
    cprintf("satp virtual address: 0x%016lx\nsatp physical address: 0x%016lx\n", satp_virtual, satp_physical);
}

static void check_alloc_page(void) {
    pmm_manager->check();
    cprintf("check_alloc_page() succeeded!\n");
}
