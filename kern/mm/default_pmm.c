#include <pmm.h>
#include <list.h>
#include <best_fit_pmm.h>
#include <stdio.h>

//lab2 2412891 请补充你在lab2中的代码
/* ==================================================================
 * lab2 任务一：连续物理内存分配器（best-fit）
 * 实验二由 2412891 完成，实验四原样沿用。
 * ==================================================================
 * 为什么这里是 best-fit 而不是 first-fit？
 *   本骨架保留了 best_fit_check() 作为 default_pmm_manager 的 check 函数，
 *   它做了一条 first-fit 过不去的断言：
 *       free_pages(p0 + 1, 2);          // 空闲块 A: [p0+1, 2 页]
 *       free_pages(p0 + 4, 1);          // 空闲块 B: [p0+4, 1 页]
 *       p1 = alloc_pages(1);
 *       assert(p0 + 4 == p1);           // 必须从"更小但够用"的 B 里拿
 *   first-fit 会顺着地址从低的 A 里切一页（得到 p0+1），断言失败；
 *   best-fit 遍历整条空闲链挑"足够大且最小"的块，才会选中 B。
 *
 * 空闲页的管理方式：
 *   全局只有一条 free_list，按页框地址递增有序地串起所有空闲块；
 *   每个空闲块的"首块"用 Page.property 记录块长（单位：页），
 *   PageProperty(page) 置位表示它是块首。块内非首页 property 为 0。
 *   nr_free 记录全部空闲页数。
 * ================================================================== */

static free_area_t free_area;

#define free_list (free_area.free_list)
#define nr_free (free_area.nr_free)

/* default_init - 初始化空闲链表与空闲页计数 */
static void
default_init(void) {
    list_init(&free_list);
    nr_free = 0;
}

/* default_init_memmap - 把 [base, base+n) 这段物理页注册成一个空闲块
 * @base: 块首的 Page 描述符
 * @n:    块内页数
 *
 * 调用链：kern_init -> pmm_init -> page_init -> init_memmap -> 本函数。
 * 进入本函数时这些页都被标记为 PG_reserved（见 page_init），
 * 这里负责清掉标志、把首块 property 设成块长、再按地址序插入空闲链。 */
static void
default_init_memmap(struct Page *base, size_t n) {
    assert(n > 0);
    struct Page *p = base;
    for (; p != base + n; p ++) {
        assert(PageReserved(p));
        p->flags = p->property = 0;
        set_page_ref(p, 0);
    }
    base->property = n;
    SetPageProperty(base);
    nr_free += n;
    /* 按页框地址升序插入，保证 free_list 始终有序（free/merge 依赖这一点） */
    if (list_empty(&free_list)) {
        list_add(&free_list, &(base->page_link));
    } else {
        list_entry_t* le = &free_list;
        while ((le = list_next(le)) != &free_list) {
            struct Page* page = le2page(le, page_link);
            if (base < page) {
                list_add_before(le, &(base->page_link));
                break;
            } else if (list_next(le) == &free_list) {
                list_add(le, &(base->page_link));
            }
        }
    }
}

/* default_alloc_pages - best-fit 分配连续 n 个物理页
 * @n: 需要的页数
 * @return: 块首页的 Page 指针；空间不足返回 NULL
 *
 * 与 first-fit 唯一的区别在"选块"这一步：first-fit 找到第一个够大的块
 * 就停，best-fit 必须把整条链扫完，留下 property 最小（但 >= n）的那块，
 * 这样剩下的碎块更少，更不容易把大块切碎。 */
static struct Page *
default_alloc_pages(size_t n) {
    assert(n > 0);
    if (n > nr_free) {
        return NULL;
    }
    struct Page *page = NULL;
    list_entry_t *le = &free_list;
    while ((le = list_next(le)) != &free_list) {
        struct Page *p = le2page(le, page_link);
        if (p->property >= n) {
            /* best-fit 的关键：在所有够用的块里挑块长最小的那个 */
            if (page == NULL || p->property < page->property) {
                page = p;
            }
        }
    }
    if (page != NULL) {
        /* 记下前驱：如果要把块尾剩余部分挂回链上，位置就在前驱之后 */
        list_entry_t* prev = list_prev(&(page->page_link));
        list_del(&(page->page_link));
        if (page->property > n) {
            /* 块比需求大：从块头切走 n 页，剩余部分成为新的块首 */
            struct Page *p = page + n;
            p->property = page->property - n;
            SetPageProperty(p);
            list_add(prev, &(p->page_link));
        }
        nr_free -= n;
        /* 被切出去的部分不再是"空闲块首" */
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
default_free_pages(struct Page *base, size_t n) {
    assert(n > 0);
    struct Page *p = base;
    for (; p != base + n; p ++) {
        assert(!PageReserved(p) && !PageProperty(p));
        p->flags = 0;
        set_page_ref(p, 0);
    }
    base->property = n;
    SetPageProperty(base);
    nr_free += n;

    if (list_empty(&free_list)) {
        list_add(&free_list, &(base->page_link));
    } else {
        list_entry_t* le = &free_list;
        while ((le = list_next(le)) != &free_list) {
            struct Page* page = le2page(le, page_link);
            if (base < page) {
                list_add_before(le, &(base->page_link));
                break;
            } else if (list_next(le) == &free_list) {
                list_add(le, &(base->page_link));
            }
        }
    }

    /* 与"低地址相邻"的空闲块合并：p + p->property == base 说明首尾相接 */
    list_entry_t* le = list_prev(&(base->page_link));
    if (le != &free_list) {
        p = le2page(le, page_link);
        if (p + p->property == base) {
            p->property += base->property;
            ClearPageProperty(base);
            list_del(&(base->page_link));
            base = p;
        }
    }

    /* 与"高地址相邻"的空闲块合并：base + base->property == p */
    le = list_next(&(base->page_link));
    if (le != &free_list) {
        p = le2page(le, page_link);
        if (base + base->property == p) {
            base->property += p->property;
            ClearPageProperty(p);
            list_del(&(p->page_link));
        }
    }
}

/* default_nr_free_pages - 返回当前空闲页总数 */
static size_t
default_nr_free_pages(void) {
    return nr_free;
}

// Framework tests: students must not modify basic_check or best_fit_check.
static void
basic_check(void) {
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

static void
best_fit_check(void) {
    int score = 0, sumscore = 6;
    int count = 0, total = 0;
    list_entry_t *le = &free_list;
    while ((le = list_next(le)) != &free_list) {
        struct Page *p = le2page(le, page_link);
        assert(PageProperty(p));
        count++, total += p->property;
    }
    assert(total == nr_free_pages());

    basic_check();

    #ifdef ucore_test
    score += 1;
    cprintf("grading: %d / %d points\n", score, sumscore);
    #endif
    struct Page *p0 = alloc_pages(5), *p1, *p2;
    assert(p0 != NULL);
    assert(!PageProperty(p0));

    #ifdef ucore_test
    score += 1;
    cprintf("grading: %d / %d points\n", score, sumscore);
    #endif
    list_entry_t free_list_store = free_list;
    list_init(&free_list);
    assert(list_empty(&free_list));
    assert(alloc_page() == NULL);

    #ifdef ucore_test
    score += 1;
    cprintf("grading: %d / %d points\n", score, sumscore);
    #endif
    unsigned int nr_free_store = nr_free;
    nr_free = 0;

    // * - - * -
    free_pages(p0 + 1, 2);
    free_pages(p0 + 4, 1);
    assert(alloc_pages(4) == NULL);
    assert(PageProperty(p0 + 1) && p0[1].property == 2);
    // * - - * *
    assert((p1 = alloc_pages(1)) != NULL);
    assert(alloc_pages(2) != NULL);
    assert(p0 + 4 == p1);

    #ifdef ucore_test
    score += 1;
    cprintf("grading: %d / %d points\n", score, sumscore);
    #endif
    p2 = p0 + 1;
    free_pages(p0, 5);
    assert((p0 = alloc_pages(5)) != NULL);
    assert(alloc_page() == NULL);

    #ifdef ucore_test
    score += 1;
    cprintf("grading: %d / %d points\n", score, sumscore);
    #endif
    assert(nr_free == 0);
    nr_free = nr_free_store;

    free_list = free_list_store;
    free_pages(p0, 5);

    le = &free_list;
    while ((le = list_next(le)) != &free_list) {
        struct Page *p = le2page(le, page_link);
        count--, total -= p->property;
    }
    assert(count == 0);
    assert(total == 0);
    #ifdef ucore_test
    score += 1;
    cprintf("grading: %d / %d points\n", score, sumscore);
    #endif
}

/* default_pmm_manager - 交给 pmm.c::init_pmm_manager 注册的管理器实例
 * 本实验骨架只保留了 best_fit_check，因此 check 指向它；相应地，
 * 前面的分配算法实现成了 best-fit，二者必须匹配。 */
const struct pmm_manager default_pmm_manager = {
    .name = "default_pmm_manager(best-fit)",
    .init = default_init,
    .init_memmap = default_init_memmap,
    .alloc_pages = default_alloc_pages,
    .free_pages = default_free_pages,
    .nr_free_pages = default_nr_free_pages,
    .check = best_fit_check,
};

/* 与 default_pmm_manager 共用同一组分配函数的 best-fit 实例，
 * 对应 kern/mm/best_fit_pmm.h 里的声明（实验二命名的保留）。 */
const struct pmm_manager best_fit_pmm_manager = {
    .name = "best_fit_pmm_manager",
    .init = default_init,
    .init_memmap = default_init_memmap,
    .alloc_pages = default_alloc_pages,
    .free_pages = default_free_pages,
    .nr_free_pages = default_nr_free_pages,
    .check = best_fit_check,
};

