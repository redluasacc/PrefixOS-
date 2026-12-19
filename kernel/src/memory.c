#include "kernel.h"
#include "io.h"

#define PAGE_SIZE 4096ULL
#define PMM_MAX_PAGES (262144ULL)
#define HEAP_BYTES (32ULL * 1024 * 1024)

extern uint8_t __kernel_start[], __kernel_end[];
extern uint64_t pml4[], pdpt[], pd0[];

typedef struct __attribute__((packed)) {
    uint64_t base;
    uint64_t len;
    uint32_t type;
    uint32_t acpi;
} e820_entry_t;

static uint8_t pmm_bitmap[PMM_MAX_PAGES / 8];
static uint64_t usable_pages;
static uint64_t free_pages;

static inline int bmp_test(uint64_t p) { return (pmm_bitmap[p >> 3] >> (p & 7)) & 1; }
static inline void bmp_set(uint64_t p) { pmm_bitmap[p >> 3] |= (uint8_t)(1u << (p & 7)); }
static inline void bmp_clear(uint64_t p) { pmm_bitmap[p >> 3] &= (uint8_t)~(1u << (p & 7)); }

static void reserve_range(uint64_t start, uint64_t end) {
    start = (start + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    end &= ~(PAGE_SIZE - 1);
    for (uint64_t a = start; a < end; a += PAGE_SIZE) {
        uint64_t p = a / PAGE_SIZE;
        if (p < PMM_MAX_PAGES && !bmp_test(p)) { bmp_set(p); if (free_pages) free_pages--; }
    }
}

void pmm_init(void) {
    memset(pmm_bitmap, 0xFF, sizeof(pmm_bitmap));
    usable_pages = 0;
    free_pages = 0;

    uint32_t count = *(volatile uint32_t *)0x5000;
    e820_entry_t *e = (e820_entry_t *)0x5010;
    if (count > 128) count = 128;
    int regions = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (e[i].type != 1) {
            if (e[i].len) klog("LOG", "pmm: E820 reserved 0x%llx-0x%llx (type %u)",
                               (unsigned long long)e[i].base,
                               (unsigned long long)(e[i].base + e[i].len), e[i].type);
            continue;
        }
        uint64_t start = (e[i].base + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        uint64_t end = (e[i].base + e[i].len) & ~(PAGE_SIZE - 1);
        if (end > PMM_MAX_PAGES * PAGE_SIZE) end = PMM_MAX_PAGES * PAGE_SIZE;
        if (end <= start) continue;
        regions++;
        klog("LOG", "pmm: usable RAM 0x%llx-0x%llx (%llu KiB)",
             (unsigned long long)start, (unsigned long long)end,
             (unsigned long long)((end - start) / 1024));
        for (uint64_t a = start; a < end; a += PAGE_SIZE) {
            uint64_t p = a / PAGE_SIZE;
            if (p == 0) continue;
            if (bmp_test(p)) { bmp_clear(p); usable_pages++; free_pages++; }
        }
    }

    reserve_range(0, 0x100000);
    klog("LOG", "pmm: reserved low memory 0x0-0x100000 (BIOS/VGA/IVT)");
    reserve_range((uint64_t)__kernel_start, (uint64_t)__kernel_end);
    klog("LOG", "pmm: reserved kernel image 0x%llx-0x%llx",
         (unsigned long long)__kernel_start, (unsigned long long)__kernel_end);
    klog("LOG", "pmm: %d usable region(s), bitmap covers up to 1 GiB", regions);
}

uint64_t pmm_alloc_frame(void) {
    uint64_t f = irq_save();
    for (uint64_t p = 1; p < PMM_MAX_PAGES; p++) {
        if (!bmp_test(p)) {
            bmp_set(p);
            if (free_pages) free_pages--;
            irq_restore(f);
            uint64_t addr = p * PAGE_SIZE;
            memset((void *)addr, 0, PAGE_SIZE);
            return addr;
        }
    }
    irq_restore(f);
    return 0;
}

void pmm_free_frame(uint64_t addr) {
    if (addr == 0 || (addr & (PAGE_SIZE - 1))) return;
    uint64_t p = addr / PAGE_SIZE;
    if (p >= PMM_MAX_PAGES) return;
    uint64_t f = irq_save();
    if (bmp_test(p)) { bmp_clear(p); free_pages++; }
    irq_restore(f);
}

void pmm_stats(uint64_t *total_kb, uint64_t *used_kb, uint64_t *free_kb) {
    uint64_t f = irq_save();
    uint64_t fr = free_pages, us = usable_pages;
    irq_restore(f);
    if (total_kb) *total_kb = us * 4;
    if (free_kb) *free_kb = fr * 4;
    if (used_kb) *used_kb = (us - fr) * 4;
}


#define PTE_P  0x001
#define PTE_RW 0x002
#define PTE_US 0x004
#define PTE_PS 0x080

static uint64_t *table_for(uint64_t *parent, int idx, int create, uint64_t flags) {
    if (parent[idx] & PTE_P) return (uint64_t *)(parent[idx] & 0x000FFFFFFFFFF000ULL);
    if (!create) return NULL;
    uint64_t frame = pmm_alloc_frame();
    if (!frame) return NULL;
    parent[idx] = frame | (flags & (PTE_RW | PTE_US)) | PTE_P;
    return (uint64_t *)frame;
}

static uint64_t *walk(uint64_t vaddr, int create, uint64_t flags, int *is_large) {
    if (is_large) *is_large = 0;
    uint64_t i4 = (vaddr >> 39) & 0x1FF, i3 = (vaddr >> 30) & 0x1FF;
    uint64_t i2 = (vaddr >> 21) & 0x1FF, i1 = (vaddr >> 12) & 0x1FF;
    uint64_t *p3 = table_for(pml4, (int)i4, create, flags);
    if (!p3) return NULL;
    uint64_t *p2 = table_for(p3, (int)i3, create, flags);
    if (!p2) return NULL;
    if (p2[i2] & PTE_PS) {
        if (is_large) *is_large = 1;
        return &p2[i2];
    }
    uint64_t *p1 = table_for(p2, (int)i2, create, flags);
    if (!p1) return NULL;
    return &p1[i1];
}

void vmm_init(void) {

}

int vmm_map_page(uint64_t vaddr, uint64_t paddr, uint64_t flags) {
    int large = 0;
    uint64_t *pte = walk(vaddr, 1, flags, &large);
    if (!pte || large) return -1;
    *pte = (paddr & ~0xFFFULL) | (flags & 0xFFF) | PTE_P;
    __asm__ volatile("invlpg (%0)" :: "r"(vaddr) : "memory");
    return 0;
}

void vmm_unmap_page(uint64_t vaddr) {
    int large = 0;
    uint64_t *pte = walk(vaddr, 0, 0, &large);
    if (pte && !large) {
        *pte = 0;
        __asm__ volatile("invlpg (%0)" :: "r"(vaddr) : "memory");
    }
}

uint64_t vmm_get_phys(uint64_t vaddr) {
    int large = 0;
    uint64_t *pte = walk(vaddr, 0, 0, &large);
    if (!pte || !(*pte & PTE_P)) return 0;
    if (large) return (*pte & ~0x1FFFFFULL) | (vaddr & 0x1FFFFFULL);
    return (*pte & 0x000FFFFFFFFFF000ULL) | (vaddr & 0xFFF);
}

int vmm_test(void) {
    uint64_t frame = pmm_alloc_frame();
    if (!frame) return 0;
    uint64_t va = 0x0000004000000000ULL;
    if (vmm_map_page(va, frame, PTE_RW | PTE_US) != 0) { pmm_free_frame(frame); return 0; }
    volatile uint64_t *p = (volatile uint64_t *)va;
    *p = 0x5052454649584F53ULL;
    int ok = (*p == 0x5052454649584F53ULL) && (vmm_get_phys(va) == frame);
    vmm_unmap_page(va);
    pmm_free_frame(frame);
    return ok;
}


static uint8_t kernel_heap[HEAP_BYTES] __attribute__((aligned(16)));
static size_t heap_pos;

void heap_init(void) { heap_pos = 0; }

void *kmalloc(size_t size) {
    if (size == 0) size = 1;
    size = (size + 15) & ~(size_t)15;
    if (heap_pos + size > HEAP_BYTES) return NULL;
    void *p = &kernel_heap[heap_pos];
    heap_pos += size;
    return p;
}

void *kzalloc(size_t size) {
    void *p = kmalloc(size);
    if (p) memset(p, 0, size);
    return p;
}

uint64_t heap_used(void) { return heap_pos; }
uint64_t heap_size(void) { return HEAP_BYTES; }
