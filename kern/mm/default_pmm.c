#include <pmm.h>
#include <list.h>
#include <string.h>
#include <default_pmm.h>

//lab2 2412891 请补充你在lab2中的代码
/* ==================================================================
 * lab2 任务一：连续物理内存分配器（first-fit，实验二由 2412891 完成）
 * ==================================================================
 * 本实验的 default_pmm_manager 是"首次适配（first-fit）"实现，
 * 与文件末尾给出的 default_check() 是对应关系：
 *
 *   default_check() 里先 free_pages(p0 + 2, 3)，再 alloc_pages(4) 必须失败、
 *   alloc_pages(3) 必须正好拿到 p0 + 2 —— 这正是"顺着空闲链找第一个
 *   足够大的块"的语义。
 *
 * 空闲页的组织方式：
 *   全局只有一条 free_list，按页框地址递增有序地串起所有空闲块；
 *   每个空闲块的"首块"用 Page.property 记录块长（单位：页），
 *   PageProperty(page) 置位表示它是块首；块内其它页的 property 为 0。
 *   nr_free 记录系统中全部空闲页数。
 *
 * 为什么 free_list 必须"按地址有序"：
 *   分配时从头往后扫，天然就是"低地址优先"的 first-fit；
 *   释放时只需要看"前驱块"和"后继块"就能判断能否与相邻块合并，
 *   不必遍历整条链去找邻居。
 * ================================================================== */

/* 全局空闲区：一条空闲块链 + 空闲页计数。
 * 注意这里不能加 static —— default_pmm.h 用 extern 声明了它，
 * 其它模块（以及评测代码）需要能看到同一个实例。 */
free_area_t free_area;

#define free_list (free_area.free_list)
#define nr_free (free_area.nr_free)

/* default_init - 初始化空闲链表与空闲页计数
 *
 * 调用链：kern_init -> pmm_init -> init_pmm_manager -> 本函数。
 * 此时还没有任何可用物理页，所以 free_list 为空、nr_free = 0。 */
static void
default_init(void)
{
    list_init(&free_list);
    nr_free = 0;
}

/* default_init_memmap - 把 [base, base+n) 这段物理页注册成一个空闲块
 * @base: 块首的 Page 描述符
 * @n:    块内页数
 *
 * 调用链：kern_init -> pmm_init -> page_init -> init_memmap -> 本函数。
 * 进入本函数时这些页都被 page_init 标记为 PG_reserved，
 * 这里负责清掉标志、把块首的 property 设成块长，再按地址序插入空闲链。 */
static void
default_init_memmap(struct Page *base, size_t n)
{
    assert(n > 0);
    struct Page *p = base;
    /* (1) 逐个页框复位：清标志、清块长、引用计数归零 */
    for (; p != base + n; p++)
    {
        assert(PageReserved(p));
        p->flags = p->property = 0;
        set_page_ref(p, 0);
    }
    /* (2) 只有块首记录块长，并置上"我是空闲块首"的标志 */
    base->property = n;
    SetPageProperty(base);
    nr_free += n;

    /* (3) 按页框地址升序插入 free_list，保证有序性 */
    if (list_empty(&free_list))
    {
        list_add(&free_list, &(base->page_link));
    }
    else
    {
        list_entry_t *le = &free_list;
        while ((le = list_next(le)) != &free_list)
        {
            struct Page *page = le2page(le, page_link);
            if (base < page)
            {
                /* 找到第一个地址更大的块，插到它前面 */
                list_add_before(le, &(base->page_link));
                break;
            }
            else if (list_next(le) == &free_list)
            {
                /* 已经到链尾，直接挂在最后一个块后面 */
                list_add(le, &(base->page_link));
            }
        }
    }
}

/* default_alloc_pages - first-fit 分配连续 n 个物理页
 * @n: 需要的页数
 * @return: 块首页的 Page 指针；空间不足返回 NULL
 *
 * 做法：从链头开始扫，找到"第一个 property >= n"的块。
 *   - 块正好等于 n：整块摘走；
 *   - 块大于 n：从块头切走 n 页，剩下的部分成为新的块首，
 *     仍插在原来块所在的位置（保持地址有序）。 */
static struct Page *
default_alloc_pages(size_t n)
{
    assert(n > 0);
    if (n > nr_free)
    {
        return NULL;
    }
    struct Page *page = NULL;
    list_entry_t *le = &free_list;
    while ((le = list_next(le)) != &free_list)
    {
        struct Page *p = le2page(le, page_link);
        if (p->property >= n)
        {
            /* first-fit：第一个够大的块就选它，立刻停止扫描 */
            page = p;
            break;
        }
    }
    if (page != NULL)
    {
        /* 先记住前驱，切块后剩余部分要插回这个位置 */
        list_entry_t *prev = list_prev(&(page->page_link));
        list_del(&(page->page_link));
        if (page->property > n)
        {
            /* 切块：page + n 起是剩下的空闲部分，作为新块首 */
            struct Page *p = page + n;
            p->property = page->property - n;
            SetPageProperty(p);
            list_add(prev, &(p->page_link));
        }
        nr_free -= n;
        /* 被分配出去的块首不再是空闲块 */
        ClearPageProperty(page);
    }
    return page;
}

/* default_free_pages - 归还连续 n 个物理页，并尽量与相邻空闲块合并
 * @base: 要归还的首个 Page
 * @n:    页数
 *
 * 三步：先复位页框字段 -> 按地址序插入 free_list -> 分别尝试与
 * 前驱块、后继块做地址相邻合并，避免空闲链被切得过于零碎。 */
static void
default_free_pages(struct Page *base, size_t n)
{
    assert(n > 0);
    struct Page *p = base;
    /* (1) 复位页框：清标志、清引用计数 */
    for (; p != base + n; p++)
    {
        assert(!PageReserved(p) && !PageProperty(p));
        p->flags = 0;
        set_page_ref(p, 0);
    }
    base->property = n;
    SetPageProperty(base);
    nr_free += n;

    /* (2) 按地址升序插回空闲链 */
    if (list_empty(&free_list))
    {
        list_add(&free_list, &(base->page_link));
    }
    else
    {
        list_entry_t *le = &free_list;
        while ((le = list_next(le)) != &free_list)
        {
            struct Page *page = le2page(le, page_link);
            if (base < page)
            {
                list_add_before(le, &(base->page_link));
                break;
            }
            else if (list_next(le) == &free_list)
            {
                list_add(le, &(base->page_link));
            }
        }
    }

    /* (3) 与"低地址相邻"的空闲块合并：p + p->property == base 说明首尾相接 */
    list_entry_t *le = list_prev(&(base->page_link));
    if (le != &free_list)
    {
        p = le2page(le, page_link);
        if (p + p->property == base)
        {
            p->property += base->property;
            ClearPageProperty(base);
            list_del(&(base->page_link));
            base = p;
        }
    }

    /* (4) 与"高地址相邻"的空闲块合并：base + base->property == p */
    le = list_next(&(base->page_link));
    if (le != &free_list)
    {
        p = le2page(le, page_link);
        if (base + base->property == p)
        {
            base->property += p->property;
            ClearPageProperty(p);
            list_del(&(p->page_link));
        }
    }
}

/* default_nr_free_pages - 返回当前空闲页总数 */
static size_t
default_nr_free_pages(void)
{
    return nr_free;
}

static void
basic_check(void)
{
    struct Page *p0, *p1, *p2;
    p0 = p1 = p2 = NULL;
    assert((p0 = alloc_page()) != NULL);
    assert((p1 = alloc_page()) != NULL);
    assert((p2 = alloc_page()) != NULL);

    assert(p0 != p1 && p0 != p2 && p1 != p2);
    assert(page_ref(p0) == 0 && page_ref(p1) == 0 && page_ref(p2) == 0);

    assert(page2pa(p0) < npage * PGSIZE);
    assert(page2pa(p1) < npage * PGSIZE);
    assert(page2pa(p2) < npage * PGSIZE);

    list_entry_t free_list_store = free_list;
    list_init(&free_list);
    assert(list_empty(&free_list));

    unsigned int nr_free_store = nr_free;
    nr_free = 0;

    assert(alloc_page() == NULL);

    free_page(p0);
    free_page(p1);
    free_page(p2);
    assert(nr_free == 3);

    assert((p0 = alloc_page()) != NULL);
    assert((p1 = alloc_page()) != NULL);
    assert((p2 = alloc_page()) != NULL);

    assert(alloc_page() == NULL);

    free_page(p0);
    assert(!list_empty(&free_list));

    struct Page *p;
    assert((p = alloc_page()) == p0);
    assert(alloc_page() == NULL);

    assert(nr_free == 0);
    free_list = free_list_store;
    nr_free = nr_free_store;

    free_page(p);
    free_page(p1);
    free_page(p2);
}

// below code is used to check the first fit allocation algorithm (your EXERCISE 1)
// NOTICE: You SHOULD NOT CHANGE basic_check, default_check functions!
static void
default_check(void)
{
    int count = 0, total = 0;
    list_entry_t *le = &free_list;
    while ((le = list_next(le)) != &free_list)
    {
        struct Page *p = le2page(le, page_link);
        assert(PageProperty(p));
        count++, total += p->property;
    }
    assert(total == nr_free_pages());

    basic_check();

    struct Page *p0 = alloc_pages(5), *p1, *p2;
    assert(p0 != NULL);
    assert(!PageProperty(p0));

    list_entry_t free_list_store = free_list;
    list_init(&free_list);
    assert(list_empty(&free_list));
    assert(alloc_page() == NULL);

    unsigned int nr_free_store = nr_free;
    nr_free = 0;

    free_pages(p0 + 2, 3);
    assert(alloc_pages(4) == NULL);
    assert(PageProperty(p0 + 2) && p0[2].property == 3);
    assert((p1 = alloc_pages(3)) != NULL);
    assert(alloc_page() == NULL);
    assert(p0 + 2 == p1);

    p2 = p0 + 1;
    free_page(p0);
    free_pages(p1, 3);
    assert(PageProperty(p0) && p0->property == 1);
    assert(PageProperty(p1) && p1->property == 3);

    assert((p0 = alloc_page()) == p2 - 1);
    free_page(p0);
    assert((p0 = alloc_pages(2)) == p2 + 1);

    free_pages(p0, 2);
    free_page(p2);

    assert((p0 = alloc_pages(5)) != NULL);
    assert(alloc_page() == NULL);

    assert(nr_free == 0);
    nr_free = nr_free_store;

    free_list = free_list_store;
    free_pages(p0, 5);

    le = &free_list;
    while ((le = list_next(le)) != &free_list)
    {
        struct Page *p = le2page(le, page_link);
        count--, total -= p->property;
    }
    assert(count == 0);
    assert(total == 0);
}

/* default_pmm_manager - 交给 pmm.c::init_pmm_manager 注册的管理器实例
 * 六个函数指针分别对应"初始化 / 注册空闲区 / 分配 / 释放 / 统计 / 自检"，
 * 上层 pmm.c 只通过这张函数表调用，因此替换算法时只需换这一张表。
 * check 指向本文件给出的 default_check()（第一次适配的自检用例），
 * 所以上面的分配算法必须是 first-fit，二者必须匹配。 */
const struct pmm_manager default_pmm_manager = {
    .name = "default_pmm_manager",
    .init = default_init,
    .init_memmap = default_init_memmap,
    .alloc_pages = default_alloc_pages,
    .free_pages = default_free_pages,
    .nr_free_pages = default_nr_free_pages,
    .check = default_check,
};

