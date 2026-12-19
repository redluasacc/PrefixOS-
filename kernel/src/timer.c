#include "kernel.h"
#include "io.h"

static volatile uint64_t ticks;
static volatile uint64_t idle_ticks;
static volatile uint64_t total_ticks;
static uint64_t boot_epoch;
static int quantum;

static uint8_t cmos_read(uint8_t reg) {
    outb(0x70, (uint8_t)(reg | 0x80));
    return inb(0x71);
}

static int bcd_to_bin(uint8_t v) { return (v & 0x0F) + ((v >> 4) * 10); }

static int rtc_ready(void) {
    for (int i = 0; i < 1000000; i++) {
        if (!(cmos_read(0x0A) & 0x80)) return 1;
    }
    return 0;
}

static uint64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (uint64_t)(era * 146097) + doe - 719468;
}

static void civil_from_days(uint64_t z, int *y, int *m, int *d) {
    z += 719468;
    uint64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int yy = (int)yoe + (int)era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned dd = doy - (153 * mp + 2) / 5 + 1;
    unsigned mm = mp + (mp < 10 ? 3 : -9);
    yy += (mm <= 2);
    *y = yy; *m = (int)mm; *d = (int)dd;
}

static uint64_t rtc_read_raw_epoch(void) {
    rtc_ready();
    uint8_t sec, min, hour, day, mon, year, cen = 0, regb;
    do {
        sec = cmos_read(0x00); min = cmos_read(0x02); hour = cmos_read(0x04);
        day = cmos_read(0x07); mon = cmos_read(0x08); year = cmos_read(0x09);
        cen = cmos_read(0x32);
        regb = cmos_read(0x0B);
        rtc_ready();
    } while (sec != cmos_read(0x00));

    if (!(regb & 0x04)) {
        sec = (uint8_t)bcd_to_bin(sec); min = (uint8_t)bcd_to_bin(min);
        hour = (uint8_t)(bcd_to_bin(hour & 0x7F) | (hour & 0x80));
        day = (uint8_t)bcd_to_bin(day); mon = (uint8_t)bcd_to_bin(mon);
        year = (uint8_t)bcd_to_bin(year); cen = (uint8_t)bcd_to_bin(cen);
    }
    int h = hour & 0x7F;
    if (!(regb & 0x02)) {
        int pm = hour & 0x80;
        h %= 12;
        if (pm) h += 12;
    }
    int yyyy = (cen >= 19 && cen <= 99) ? cen * 100 + year : 2000 + year;
    uint64_t days = days_from_civil(yyyy, mon, day);
    return days * 86400ULL + (uint64_t)h * 3600 + (uint64_t)min * 60 + sec;
}

void timer_init(void) {
    ticks = 0;
    idle_ticks = 0;
    total_ticks = 0;
    quantum = 5;
    boot_epoch = rtc_read_raw_epoch();
    uint32_t div = 1193182 / TIMER_HZ;
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)(div & 0xFF));
    outb(0x40, (uint8_t)((div >> 8) & 0xFF));
}

void timer_irq(void) {
    ticks++;
    total_ticks++;
    int c = current_task;
    if (c >= 0 && tasks[c].used) {
        tasks[c].runtime_ticks++;
        if (tasks[c].waiting) idle_ticks++;
    }
    if (--quantum <= 0) {
        quantum = 5;
        sched_need_resched = 1;
    }
}

uint64_t timer_ticks(void) { return ticks; }
uint32_t timer_uptime_seconds(void) { return (uint32_t)(ticks / TIMER_HZ); }
uint64_t rtc_epoch_at_boot(void) { return boot_epoch; }
uint64_t now_epoch(void) { return boot_epoch + ticks / TIMER_HZ; }

void format_datetime(uint64_t epoch, char *datebuf, char *timebuf) {
    uint64_t days = epoch / 86400;
    uint32_t rem = (uint32_t)(epoch % 86400);
    int y, m, d;
    civil_from_days(days, &y, &m, &d);
    if (datebuf) snprintf(datebuf, 16, "%04d-%02d-%02d", y, m, d);
    if (timebuf) snprintf(timebuf, 16, "%02u:%02u:%02u", rem / 3600, (rem / 60) % 60, rem % 60);
}

void cpu_stats(uint32_t *load_percent) {
    uint64_t total = total_ticks, idle = idle_ticks;
    if (total == 0) { *load_percent = 0; return; }
    uint64_t busy = total > idle ? total - idle : 0;
    *load_percent = (uint32_t)((busy * 100) / total);
}
