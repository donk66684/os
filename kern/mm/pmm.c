#include <default_pmm.h>
#include <defs.h>
#include <error.h>
#include <kmalloc.h>
#include <memlayout.h>
#include <mmu.h>
#include <pmm.h>
#include <sbi.h>
#include <dtb.h>
#include <stdio.h>
#include <string.h>
#include <sync.h>
#include <vmm.h>
#include <riscv.h>
/* print_pgdir() 需要判断"当前进程有没有自己的地址空间"，
 * 因此这里需要 proc.h 提供的 current 与 struct proc_struct。 */
#include <proc.h>

// virtual address of physical page array
struct Page *pages;
// amount of physical memory (in pages)
size_t npage = 0;
// The kernel image is mapped at VA=KERNBASE and PA=info.base
uint_t va_pa_offset;
// memory starts at 0x80000000 in RISC-V
const size_t nbase = DRAM_BASE / PGSIZE;

// virtual address of boot-time page directory
pde_t *boot_pgdir_va = NULL;
// physical address of boot-time page directory
uintptr_t boot_pgdir_pa;

// physical memory management
const struct pmm_manager *pmm_manager;

static void check_alloc_page(void);
static void check_pgdir(void);
static void check_boot_pgdir(void);

// init_pmm_manager - initialize a pmm_manager instance
static void init_pmm_manager(void)
{
    pmm_manager = &default_pmm_manager;
    cprintf("memory management: %s\n", pmm_manager->name);
    pmm_manager->init();
}

// init_memmap - call pmm->init_memmap to build Page struct for free memory
static void init_memmap(struct Page *base, size_t n)
{
    pmm_manager->init_memmap(base, n);
}

// alloc_pages - call pmm->alloc_pages to allocate a continuous n*PAGESIZE
// memory
struct Page *alloc_pages(size_t n)
{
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
void free_pages(struct Page *base, size_t n)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        pmm_manager->free_pages(base, n);
    }
    local_intr_restore(intr_flag);
}

// nr_free_pages - call pmm->nr_free_pages to get the size (nr*PAGESIZE)
// of current free memory
size_t nr_free_pages(void)
{
    size_t ret;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        ret = pmm_manager->nr_free_pages();
    }
    local_intr_restore(intr_flag);
    return ret;
}

//lab2 2412891 请补充你在lab2中的代码
/* ==================================================================
 * lab2 任务一：物理内存初始化（实验二由 2412891 完成，lab5 原样沿用）
 * ==================================================================
 * 职责：把"内核从 OpenSBI 手里接过来的那段 DRAM"整理成 ucore 自己能
 * 用 alloc_page()/free_page() 管理的空闲物理页池。
 *
 * 关键点（按执行顺序）：
 *   1) 物理内存的 base/size 来自设备树（dtb_init 已解析好），是物理地址；
 *   2) 每个物理页都要有一个 struct Page 描述符，描述符数组本身也占内存，
 *      所以它紧跟在内核镜像末尾（end 之后）按页对齐摆放；
 *   3) 描述符数组 + 内核镜像 + OpenSBI 占用的部分都必须标记为 reserved，
 *      只有剩下的连续区间才能 init_memmap() 交给 pmm_manager 管理；
 *   4) va_pa_offset 是内核直接映射的偏移量：KVA = PA + va_pa_offset。
 *      PADDR/KADDR 两个宏完全依赖它，因此必须在任何 KADDR/PADDR 之前赋值。
 * ================================================================== */
static void
page_init(void)
{
    extern char end[];

    /* (1) 先从设备树拿到物理内存区间。DTB 给的是物理地址，不是虚拟地址。 */
    uint64_t mem_base = get_memory_base();
    uint64_t mem_size = get_memory_size();
    if (mem_base == 0 || mem_size == 0 ||
        mem_size > (~(uint64_t)0 - mem_base))
    {
        panic("invalid physical memory range from device tree");
    }

    uint64_t mem_end = mem_base + mem_size;
    if (mem_end <= mem_base || PPN(mem_end) <= nbase)
    {
        panic("physical memory range has no usable pages");
    }

    /* (2) 建立直接映射偏移量，并算出物理页总数。
     *     npage 是"物理地址右移 12 位"的上界，KADDR 靠它做合法性检查。 */
    va_pa_offset = PHYSICAL_MEMORY_OFFSET;
    npage = PPN(mem_end);

    /* (3) 在内核镜像结束处（end）之后按页对齐摆放 Page 描述符数组。
     *     描述符数组只覆盖 [nbase, npage) 这段真实可用的物理页。 */
    pages = (struct Page *)ROUNDUP((uintptr_t)end, PGSIZE);
    size_t page_count = npage - nbase;
    for (size_t i = 0; i < page_count; i++)
    {
        pages[i].flags = 0;
        pages[i].property = 0;
        set_page_ref(&pages[i], 0);
        /* 先全部按 reserved 处理，后面再通过 init_memmap 放出一部分 */
        SetPageReserved(&pages[i]);
        list_init(&pages[i].page_link);
    }

    /* (4) 空闲区从"内核镜像末尾"和"描述符数组末尾"里更靠后的那个开始，
     *     避免把内核代码或描述符数组当成空闲页分配出去。 */
    uintptr_t kernel_end_pa = PADDR((uintptr_t)end);
    uintptr_t pages_end_pa = PADDR((uintptr_t)(pages + page_count));
    uintptr_t free_begin = ROUNDUP(kernel_end_pa > pages_end_pa
                                       ? kernel_end_pa
                                       : pages_end_pa,
                                   PGSIZE);
    if (free_begin < mem_base)
    {
        free_begin = ROUNDUP((uintptr_t)mem_base, PGSIZE);
    }
    uintptr_t free_end = ROUNDDOWN((uintptr_t)mem_end, PGSIZE);

    cprintf("physical memory map:\n");
    cprintf("  memory: 0x%016lx, [0x%016lx, 0x%016lx].\n",
            (unsigned long)mem_size, (unsigned long)mem_base,
            (unsigned long)(mem_end - 1));

    /* (5) 只有完整且按页对齐的物理页框才能交给页面分配器。 */
    if (free_begin < free_end)
    {
        init_memmap(pa2page(free_begin), (free_end - free_begin) / PGSIZE);
    }
}

// boot_map_segment - setup&enable the paging mechanism
// parameters
//  la:   linear address of this memory need to map (after x86 segment map)
//  size: memory size
//  pa:   physical address of this memory
//  perm: permission of this memory
static void boot_map_segment(pde_t *pgdir, uintptr_t la, size_t size,
                             uintptr_t pa, uint32_t perm)
{
    assert(PGOFF(la) == PGOFF(pa));
    size_t n = ROUNDUP(size + PGOFF(la), PGSIZE) / PGSIZE;
    la = ROUNDDOWN(la, PGSIZE);
    pa = ROUNDDOWN(pa, PGSIZE);
    for (; n > 0; n--, la += PGSIZE, pa += PGSIZE)
    {
        pte_t *ptep = get_pte(pgdir, la, 1);
        assert(ptep != NULL);
        *ptep = pte_create(pa >> PGSHIFT, PTE_V | perm);
    }
}

// boot_alloc_page - allocate one page using pmm->alloc_pages(1)
// return value: the kernel virtual address of this allocated page
// note: this function is used to get the memory for PDT(Page Directory
// Table)&PT(Page Table)
static void *boot_alloc_page(void)
{
    struct Page *p = alloc_page();
    if (p == NULL)
    {
        panic("boot_alloc_page failed.\n");
    }
    return page2kva(p);
}

// pmm_init - setup a pmm to manage physical memory, build PDT&PT to setup
// paging mechanism
//         - check the correctness of pmm & paging mechanism, print PDT&PT
void pmm_init(void)
{
    // We need to alloc/free the physical memory (granularity is 4KB or other
    // size).
    // So a framework of physical memory manager (struct pmm_manager)is defined
    // in pmm.h
    // First we should init a physical memory manager(pmm) based on the
    // framework.
    // Then pmm can alloc/free the physical memory.
    // Now the first_fit/best_fit/worst_fit/buddy_system pmm are available.
    init_pmm_manager();

    // detect physical memory space, reserve already used memory,
    // then use pmm->init_memmap to create free page list
    page_init();

    // use pmm->check to verify the correctness of the alloc/free function in a
    // pmm
    check_alloc_page();

    // create boot_pgdir, an initial page directory(Page Directory Table, PDT)
    extern char boot_page_table_sv39[];
    boot_pgdir_va = (pte_t *)boot_page_table_sv39;
    boot_pgdir_pa = PADDR(boot_pgdir_va);

    check_pgdir();

    static_assert(KERNBASE % PTSIZE == 0 && KERNTOP % PTSIZE == 0);

    // now the basic virtual memory map(see memalyout.h) is established.
    // check the correctness of the basic virtual memory map.
    check_boot_pgdir();

    kmalloc_init();
}

// get_pte - get pte and return the kernel virtual address of this pte for la
//        - if the PT contians this pte didn't exist, alloc a page for PT
// parameter:
//  pgdir:  the kernel virtual base address of PDT
//  la:     the linear address need to map
//  create: a logical value to decide if alloc a page for PT
// return vaule: the kernel virtual address of this pte
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create)
{
    pde_t *pdep1 = &pgdir[PDX1(la)];
    if (!(*pdep1 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep1 = pte_create(page2ppn(page), PTE_U | PTE_V);
    }

    pde_t *pdep0 = &((pde_t *)KADDR(PDE_ADDR(*pdep1)))[PDX0(la)];
    if (!(*pdep0 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep0 = pte_create(page2ppn(page), PTE_U | PTE_V);
    }
    return &((pte_t *)KADDR(PDE_ADDR(*pdep0)))[PTX(la)];
}

// get_page - get related Page struct for linear address la using PDT pgdir
struct Page *get_page(pde_t *pgdir, uintptr_t la, pte_t **ptep_store)
{
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep_store != NULL)
    {
        *ptep_store = ptep;
    }
    if (ptep != NULL && *ptep & PTE_V)
    {
        return pte2page(*ptep);
    }
    return NULL;
}

// page_remove_pte - free an Page sturct which is related linear address la
//                - and clean(invalidate) pte which is related linear address la
// note: PT is changed, so the TLB need to be invalidate
static inline void page_remove_pte(pde_t *pgdir, uintptr_t la, pte_t *ptep)
{
    if (*ptep & PTE_V)
    {
        struct Page *page = pte2page(*ptep);
        page_ref_dec(page);
        if (page_ref(page) == 0)
        {
            free_page(page);
        }
        *ptep = 0;
        tlb_invalidate(pgdir, la);
    }
}

void unmap_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    do
    {
        pte_t *ptep = get_pte(pgdir, start, 0);
        if (ptep == NULL)
        {
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }
        if (*ptep != 0)
        {
            page_remove_pte(pgdir, start, ptep);
        }
        start += PGSIZE;
    } while (start != 0 && start < end);
}

void exit_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    uintptr_t d1start, d0start;
    int free_pt, free_pd0;
    pde_t *pd0, *pt, pde1, pde0;
    d1start = ROUNDDOWN(start, PDSIZE);
    d0start = ROUNDDOWN(start, PTSIZE);
    do
    {
        // level 1 page directory entry
        pde1 = pgdir[PDX1(d1start)];
        // if there is a valid entry, get into level 0
        // and try to free all page tables pointed to by
        // all valid entries in level 0 page directory,
        // then try to free this level 0 page directory
        // and update level 1 entry
        if (pde1 & PTE_V)
        {
            pd0 = page2kva(pde2page(pde1));
            // try to free all page tables
            free_pd0 = 1;
            do
            {
                pde0 = pd0[PDX0(d0start)];
                if (pde0 & PTE_V)
                {
                    pt = page2kva(pde2page(pde0));
                    // try to free page table
                    free_pt = 1;
                    for (int i = 0; i < NPTEENTRY; i++)
                        if (pt[i] & PTE_V)
                        {
                            free_pt = 0;
                            break;
                        }
                    // free it only when all entry are already invalid
                    if (free_pt)
                    {
                        free_page(pde2page(pde0));
                        pd0[PDX0(d0start)] = 0;
                    }
                }
                else
                    free_pd0 = 0;
                d0start += PTSIZE;
            } while (d0start != 0 && d0start < d1start + PDSIZE && d0start < end);
            // free level 0 page directory only when all pde0s in it are already invalid
            if (free_pd0)
            {
                free_page(pde2page(pde1));
                pgdir[PDX1(d1start)] = 0;
            }
        }
        d1start += PDSIZE;
        d0start = d1start;
    } while (d1start != 0 && d1start < end);
}


//lab5 function3 2413740
/* ==================================================================
 * lab5 功能模块三（下半）：按页复制用户地址空间内容 copy_range
 * ==================================================================
 * 这是 fork 复制地址空间的"最后一公里"：dup_mmap() 负责按 vma 粒度
 * 复制虚拟内存区间，本函数负责把 [start, end) 区间里"父进程真正映射过"
 * 的每一页，复制成一个属于子进程的新物理页，并在子页表里建立同样的映射。
 *
 * 为什么不直接共享页面？
 *   本实验的普通 fork 要求父子进程有各自独立的物理页（写时复制属于
 *   Challenge 的内容），所以这里做的是"真拷贝"：新分配一页，
 *   memcpy 整页内容，再用完全相同的权限位建立子进程的页表项。
 *
 * 几个必须注意的点：
 *   1) start/end 必须页对齐，且落在用户地址空间内（USER_ACCESS）；
 *   2) 父进程某个地址可能根本没映射（比如 bss 尾部不满一页的部分，
 *      或者 vma 覆盖但从未分配的页）：此时 *ptep 不存在或 PTE_V=0，
 *      直接跳过，不能凭空给子进程分配页面；
 *   3) 跨过一整张页表（PTSIZE = 512 页）都没找到页表时，可以整段跳过，
 *      避免逐页调用 get_pte；
 *   4) 新页的引用计数必须是 1（只有子进程的一张页表引用它），
 *      否则 free_page 永远不会真正归还这一页。
 * ================================================================== */
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    /* 逐页处理；start != 0 的判断防止地址回绕后再也停不下来 */
    do
    {
        /* (1) 找父进程在这一页上的页表项（create = 0：不许新建页表页） */
        pte_t *ptep = get_pte(from, start, 0), *nptep;
        if (ptep == NULL)
        {
            /* 这一整张页表都不存在，直接跳到下一个 PTSIZE 边界 */
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }

        /* (2) 父进程该页确实有有效映射时才复制 */
        if (*ptep & PTE_V)
        {
            /* 子进程侧按需分配页表页 */
            if ((nptep = get_pte(to, start, 1)) == NULL)
            {
                return -E_NO_MEM;
            }
            /* 继承父进程原有的权限位（PTE_USER 是权限位掩码） */
            uint32_t perm = (*ptep & PTE_USER);
            struct Page *page = pte2page(*ptep);

            /* (3) 为子进程分配一页新的物理页并整页复制内容 */
            struct Page *npage = alloc_page();
            assert(page != NULL && npage != NULL);
            void *src_kva = page2kva(page);
            void *dst_kva = page2kva(npage);
            memcpy(dst_kva, src_kva, PGSIZE);

            /* (4) 在子进程页表里建立映射。
             *     这里直接写页表项，所以引用计数要自己设成 1；
             *     若改用 page_insert()，它会自己加引用计数，二者不能混用。 */
            *nptep = pte_create(page2ppn(npage), perm);
            set_page_ref(npage, 1);
        }

        start += PGSIZE;
    } while (start != 0 && start < end);
    return 0;
}


//lab4 2412891 请补充你在lab4中的代码
/* ==================================================================
 * lab4 功能模块一：虚拟内存页操作（实验四由 2412891 完成，lab5 沿用）
 * ==================================================================
 * 这两个函数是"页表维护"的最小闭环，把 get_pte() 找出来的页表项
 * 变成一个真正生效的映射，或者把已有映射安全地撤销。
 * 注意 page_remove_pte() 在本文件前面已经给出，这里只补两个对外接口。
 *
 * 设计要点：
 *   - 页表项内容、物理页引用计数、TLB 三者必须同步；
 *   - page_insert 不能简单覆盖旧项：
 *       * 旧项本来就指向同一个 page 时要避免引用计数多加一次；
 *       * 旧项指向别的 page 时要先把它 remove 掉（否则那页永远漏掉）；
 *   - page_remove 必须是幂等的：没映射时安静返回，不能当成异常。
 * ================================================================== */

/* page_insert - 在 pgdir 上把物理页 page 映射到线性地址 la
 * @pgdir: 页表基址（内核虚拟地址）
 * @page:  要挂上去的物理页
 * @la:    目标线性地址（不要求页对齐，内部按页处理）
 * @perm:  权限位（PTE_W / PTE_R / PTE_U ...，PTE_V 由 pte_create 自动补）
 * @return: 0 成功；-E_NO_MEM 表示中间级页表页分配失败
 *
 * 失败时必须保证"没有留下半完成的映射"，因此 get_pte 失败就直接返回，
 * 此时既没有改页表项也没有加引用计数。 */
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm)
{
    /* create=1：允许必要时分配中间级页表页，失败会返回 NULL */
    pte_t *ptep = get_pte(pgdir, la, 1);
    if (ptep == NULL)
    {
        return -E_NO_MEM;
    }

    /* 先加引用计数：无论后面走哪条分支，这一页都将被一个页表项引用 */
    page_ref_inc(page);

    if (*ptep & PTE_V)
    {
        struct Page *p = pte2page(*ptep);
        if (p == page)
        {
            /* 同一页被重复映射到同一地址：刚才多加的一次引用要退回去，
             * 否则引用计数会随重复 page_insert 无限增长。 */
            page_ref_dec(page);
        }
        else
        {
            /* 该地址原来映射的是别的物理页：先把旧映射彻底拆掉
             * （引用计数 -1，必要时释放旧页），再写新项。 */
            page_remove_pte(pgdir, la, ptep);
        }
    }

    /* 写入新页表项。pte_create 内部已经 OR 上了 PTE_V，
     * 所以这里只需要传调用者要求的权限位。 */
    *ptep = pte_create(page2ppn(page), perm);
    /* 页表变了，对应的地址翻译必须失效 */
    tlb_invalidate(pgdir, la);
    return 0;
}

/* page_remove - 删除线性地址 la 上的映射（幂等接口）
 * @pgdir: 页表基址
 * @la:    要撤销映射的线性地址
 *
 * 与 page_insert 不同，这里 create=0：不新建任何页表页。若中间级页表
 * 本来就不存在，get_pte 返回 NULL，说明该地址从未被映射，静默返回即可。 */
void page_remove(pde_t *pgdir, uintptr_t la)
{
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep != NULL)
    {
        page_remove_pte(pgdir, la, ptep);
    }
}


// invalidate a TLB entry, but only if the page tables being
// edited are the ones currently in use by the processor.
void tlb_invalidate(pde_t *pgdir, uintptr_t la)
{
    asm volatile("sfence.vma %0" : : "r"(la));
}

// pgdir_alloc_page - call alloc_page & page_insert functions to
//                  - allocate a page size memory & setup an addr map
//                  - pa<->la with linear address la and the PDT pgdir
struct Page *pgdir_alloc_page(pde_t *pgdir, uintptr_t la, uint32_t perm)
{
    struct Page *page = alloc_page();
    if (page != NULL)
    {
        if (page_insert(pgdir, page, la, perm) != 0)
        {
            free_page(page);
            return NULL;
        }
        // swap_map_swappable(check_mm_struct, la, page, 0);
        page->pra_vaddr = la;
        assert(page_ref(page) == 1);
        // cprintf("get No. %d  page: pra_vaddr %x, pra_link.prev %x,
        // pra_link_next %x in pgdir_alloc_page\n", (page-pages),
        // page->pra_vaddr,page->pra_page_link.prev,
        // page->pra_page_link.next);
    }

    return page;
}

static void check_alloc_page(void)
{
    pmm_manager->check();
    cprintf("check_alloc_page() succeeded!\n");
}

static void check_pgdir(void)
{
    // assert(npage <= KMEMSIZE / PGSIZE);
    // The memory starts at 2GB in RISC-V
    // so npage is always larger than KMEMSIZE / PGSIZE
    size_t nr_free_store;

    nr_free_store = nr_free_pages();

    assert(npage <= KERNTOP / PGSIZE);
    assert(boot_pgdir_va != NULL && (uint32_t)PGOFF(boot_pgdir_va) == 0);
    assert(get_page(boot_pgdir_va, 0x0, NULL) == NULL);

    struct Page *p1, *p2;
    p1 = alloc_page();
    assert(page_insert(boot_pgdir_va, p1, 0x0, 0) == 0);

    pte_t *ptep;
    assert((ptep = get_pte(boot_pgdir_va, 0x0, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert(page_ref(p1) == 1);

    ptep = (pte_t *)KADDR(PDE_ADDR(boot_pgdir_va[0]));
    ptep = (pte_t *)KADDR(PDE_ADDR(ptep[0])) + 1;
    assert(get_pte(boot_pgdir_va, PGSIZE, 0) == ptep);

    p2 = alloc_page();
    assert(page_insert(boot_pgdir_va, p2, PGSIZE, PTE_U | PTE_W) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(*ptep & PTE_U);
    assert(*ptep & PTE_W);
    assert(boot_pgdir_va[0] & PTE_U);
    assert(page_ref(p2) == 1);

    assert(page_insert(boot_pgdir_va, p1, PGSIZE, 0) == 0);
    assert(page_ref(p1) == 2);
    assert(page_ref(p2) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert((*ptep & PTE_U) == 0);

    page_remove(boot_pgdir_va, 0x0);
    assert(page_ref(p1) == 1);
    assert(page_ref(p2) == 0);

    page_remove(boot_pgdir_va, PGSIZE);
    assert(page_ref(p1) == 0);
    assert(page_ref(p2) == 0);

    assert(page_ref(pde2page(boot_pgdir_va[0])) == 1);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_pgdir() succeeded!\n");
}

static void check_boot_pgdir(void)
{
    size_t nr_free_store;
    pte_t *ptep;
    int i;

    nr_free_store = nr_free_pages();

    for (i = ROUNDDOWN(KERNBASE, PGSIZE); i < npage * PGSIZE; i += PGSIZE)
    {
        assert((ptep = get_pte(boot_pgdir_va, (uintptr_t)KADDR(i), 0)) != NULL);
        assert(PTE_ADDR(*ptep) == i);
    }

    assert(boot_pgdir_va[0] == 0);

    struct Page *p;
    p = alloc_page();
    assert(page_insert(boot_pgdir_va, p, 0x100, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 1);
    assert(page_insert(boot_pgdir_va, p, 0x100 + PGSIZE, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 2);

    const char *str = "ucore: Hello world!!";
    strcpy((void *)0x100, str);
    assert(strcmp((void *)0x100, (void *)(0x100 + PGSIZE)) == 0);

    *(char *)(page2kva(p) + 0x100) = '\0';
    assert(strlen((const char *)0x100) == 0);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(p);
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_boot_pgdir() succeeded!\n");
}

// perm2str - use string 'u,r,w,-' to present the permission
static const char *perm2str(int perm)
{
    static char str[4];
    str[0] = (perm & PTE_U) ? 'u' : '-';
    str[1] = 'r';
    str[2] = (perm & PTE_W) ? 'w' : '-';
    str[3] = '\0';
    return str;
}

// get_pgtable_items - In [left, right] range of PDT or PT, find a continuous
// linear addr space
//                  - (left_store*X_SIZE~right_store*X_SIZE) for PDT or PT
//                  - X_SIZE=PTSIZE=4M, if PDT; X_SIZE=PGSIZE=4K, if PT
// paramemters:
//  left:        no use ???
//  right:       the high side of table's range
//  start:       the low side of table's range
//  table:       the beginning addr of table
//  left_store:  the pointer of the high side of table's next range
//  right_store: the pointer of the low side of table's next range
//  return value: 0 - not a invalid item range, perm - a valid item range with
//  perm permission
static int get_pgtable_items(size_t left, size_t right, size_t start,
                             uintptr_t *table, size_t *left_store,
                             size_t *right_store)
{
    if (start >= right)
    {
        return 0;
    }
    while (start < right && !(table[start] & PTE_V))
    {
        start++;
    }
    if (start < right)
    {
        if (left_store != NULL)
        {
            *left_store = start;
        }
        int perm = (table[start++] & PTE_USER);
        while (start < right && (table[start] & PTE_USER) == perm)
        {
            start++;
        }
        if (right_store != NULL)
        {
            *right_store = start;
        }
        return perm;
    }
    return 0;
}

/* print_pgdir - 打印当前进程页目录 / 页表里的有效映射（sys_pgdir 的服务端）
 *
 * 骨架把 print_pgdir() 的声明留在 pmm.h，实现属于 lab2/lab4 的既有代码，
 * user/pgdir.c 通过 sys_pgdir 调用它。
 *
 * 借助本文件已有的 get_pgtable_items() 做两层扫描：
 *   外层扫页目录（PDE），每次得到一段权限相同的 PDE 区间；
 *   内层对该 PDE 指向的页表（PT）再扫一遍，得到权限相同的 PTE 区间。
 * 输出形如
 *     0x0000000000800000-0x0000000000802000  u-x
 * 便于人眼判断某段用户地址是否被正确映射：
 *   u = PTE_U（用户态可访问），w = PTE_W（可写），x = PTE_X（可执行）。
 * ----------------------------------- */
void print_pgdir(void)
{
    cprintf("-------------------- BEGIN --------------------\n");
    /* 进程有自己的地址空间就打印它的页目录，否则退回内核页目录 */
    pde_t *pgdir = (current != NULL && current->mm != NULL)
                       ? current->mm->pgdir
                       : boot_pgdir_va;
    size_t left = 0, right = 0, l = 0, r = 0;
    int perm, perm2;

    /* 外层：扫页目录，right 同时充当下一轮的扫描起点 */
    while ((perm = get_pgtable_items(0, NPDEENTRY, right, pgdir, &left, &right)) != 0)
    {
        if (perm != PTE_V)
        {
            /* 带权限位说明这本身就是一个大页叶子项：直接按目录粒度输出 */
            cprintf("  0x%016lx-0x%016lx  %c%c%c\n",
                    (uintptr_t)left << PDX1SHIFT, (uintptr_t)right << PDX1SHIFT,
                    (perm & PTE_U) ? 'u' : '-',
                    (perm & PTE_W) ? 'w' : '-',
                    (perm & PTE_X) ? 'x' : '-');
            continue;
        }
        /* 内层：进去扫这张页表，输出用户程序真正关心的细粒度映射 */
        uintptr_t *pt = (uintptr_t *)KADDR(PDE_ADDR(pgdir[left]));
        l = r = 0;
        while ((perm2 = get_pgtable_items(0, NPTEENTRY, r, pt, &l, &r)) != 0)
        {
            cprintf("  0x%016lx-0x%016lx  %c%c%c\n",
                    ((uintptr_t)left << PDX1SHIFT) | (l << PTXSHIFT),
                    ((uintptr_t)left << PDX1SHIFT) | (r << PTXSHIFT),
                    (perm2 & PTE_U) ? 'u' : '-',
                    (perm2 & PTE_W) ? 'w' : '-',
                    (perm2 & PTE_X) ? 'x' : '-');
        }
    }
    cprintf("-------------------- END --------------------\n");
}
