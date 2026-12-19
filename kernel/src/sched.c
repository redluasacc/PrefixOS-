#include "kernel.h"
#include "io.h"

#define TASK_STACK_SIZE 16384
#define TASK_QUANTUM 5

static uint8_t task_stacks[MAX_TASKS][TASK_STACK_SIZE] __attribute__((aligned(16)));
task_t tasks[MAX_TASKS];
volatile int current_task = -1;
volatile int sched_need_resched = 0;
static int next_pid = 2;

extern void context_switch(uint64_t *old_rsp, uint64_t new_rsp);
extern void task_trampoline(void);

void sched_init(void) {
    memset(tasks, 0, sizeof(tasks));
    tasks[0].used = 1;
    tasks[0].pid = 1;
    tasks[0].state = 2;
    strncpy(tasks[0].name, "shell", TASK_NAME_LEN - 1);
    tasks[0].rsp = 0;
    current_task = 0;
    next_pid = 2;
    sched_need_resched = 0;
}

int task_create(const char *name, void (*entry)(void)) {
    if (!entry) return -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].used) continue;
        memset(&tasks[i], 0, sizeof(tasks[i]));
        tasks[i].used = 1;
        tasks[i].pid = next_pid++;
        tasks[i].state = 1;
        strncpy(tasks[i].name, name, TASK_NAME_LEN - 1);
        tasks[i].entry = (void *)entry;

        uint64_t top = ((uint64_t)&task_stacks[i][TASK_STACK_SIZE]) & ~0xFULL;
        uint64_t *sp = (uint64_t *)top;
        *--sp = (uint64_t)task_trampoline;
        *--sp = 0;
        *--sp = 0;
        *--sp = 0;
        *--sp = 0;
        *--sp = 0;
        *--sp = 0;
        tasks[i].rsp = (uint64_t)sp;
        return tasks[i].pid;
    }
    return -1;
}

void task_entry_wrapper(void) {
    int c = current_task;
    if (c > 0 && tasks[c].entry) {
        void (*fn)(void) = (void (*)(void))tasks[c].entry;
        fn();
    }
}

void task_exit(void) {
    int c = current_task;
    if (c <= 0) return;
    tasks[c].state = 3;
    tasks[c].waiting = 0;
    for (;;) schedule();
}

void schedule(void) {
    uint64_t flags = irq_save();
    int prev = current_task;
    if (prev < 0) { irq_restore(flags); return; }

    if (tasks[prev].used && tasks[prev].state == 2) tasks[prev].state = 1;

    uint64_t now = timer_ticks();
    int next = -1;
    for (int n = 1; n < MAX_TASKS; n++) {
        int j = (prev + n) % MAX_TASKS;
        if (!tasks[j].used) continue;
        if (tasks[j].state != 1) continue;
        if (tasks[j].wake_tick && tasks[j].wake_tick > now) continue;
        next = j;
        break;
    }
    if (next < 0) {

        if (prev >= 0 && tasks[prev].used && tasks[prev].state != 3) {
            tasks[prev].state = 2;
            irq_restore(flags);
            return;
        }
        next = 0;
        if (!tasks[0].used || tasks[0].state == 3) { irq_restore(flags); for (;;) hlt(); }
    }
    if (next == prev) {
        tasks[prev].state = 2;
        irq_restore(flags);
        return;
    }

    tasks[next].state = 2;
    tasks[next].wake_tick = 0;
    current_task = next;
    context_switch(&tasks[prev].rsp, tasks[next].rsp);
    irq_restore(flags);
}

void sched_yield(void) { schedule(); }

void task_sleep_ms(uint32_t ms) {
    if (ms == 0) { sched_yield(); return; }
    int c = current_task;
    if (c < 0) return;
    uint64_t end = timer_ticks() + (ms * TIMER_HZ + 999) / 1000;
    tasks[c].waiting = 1;
    while (timer_ticks() < end) {
        tasks[c].wake_tick = end;
        schedule();
        if (timer_ticks() < end) {
            __asm__ volatile("sti; hlt" ::: "memory");
        }
    }
    tasks[c].wake_tick = 0;
    tasks[c].waiting = 0;
}

int sched_kill(int pid) {
    if (pid <= 1) return -1;
    uint64_t flags = irq_save();
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].used && tasks[i].pid == pid && tasks[i].state != 3) {
            tasks[i].state = 3;
            tasks[i].waiting = 0;
            irq_restore(flags);
            return 0;
        }
    }
    irq_restore(flags);
    return -1;
}

int sched_count_running(void) {
    int n = 0;
    for (int i = 0; i < MAX_TASKS; i++) if (tasks[i].used && tasks[i].state != 3) n++;
    return n;
}

void kworker_task(void) {
    volatile uint32_t acc = 1;
    for (;;) {
        int c = current_task;
        if (c > 0) tasks[c].waiting = 0;
        for (uint32_t i = 0; i < 40000; i++) acc = acc * 33u + i;
        if (c > 0) tasks[c].waiting = 1;
        for (int i = 0; i < 6; i++) hlt();
        if (c > 0) tasks[c].waiting = 0;
        sched_yield();
    }
}

void idle_task(void) {
    for (;;) {
        int c = current_task;
        if (c > 0) tasks[c].waiting = 1;
        hlt();
        if (c > 0) tasks[c].waiting = 0;
        sched_yield();
    }
}

void clock_task(void) {
    for (;;) {
        int c = current_task;
        if (c > 0) tasks[c].waiting = 1;
        for (int i = 0; i < 20; i++) hlt();
        if (c > 0) tasks[c].waiting = 0;
        sched_yield();
    }
}
