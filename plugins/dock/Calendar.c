/* Calendar.mcdock: the leaf of the day. Attach any organiser to it. */
#include "mcdock.h"

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

struct DosLibrary *DOSBase;

const char mcdock_name[] = "Calendar.mcdock";
const char mcdock_id[] = "Calendar.mcdock 1.1 (24.12.2026)\r\n";

static BOOL g_polish;

ULONG mcdock_lib_init(void) {
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    g_polish = mcdock_polish();
    return DOSBase != NULL;
}

void mcdock_lib_exit(void) {
    if (DOSBase) CloseLibrary((struct Library *)DOSBase);
    DOSBase = NULL;
}

/* The instance holds what it shows. */
static LONG now(void) {
    struct DateStamp ds;
    DateStamp(&ds);
    return ds.ds_Days;
}

ULONG mcdock_create(void) {
    LONG *shown = AllocVec(sizeof(LONG), MEMF_ANY);
    if (shown) *shown = now();
    return (ULONG)shown;
}

void mcdock_dispose(ULONG inst) {
    FreeVec((APTR)inst);
}

ULONG mcdock_tick(ULONG inst) {
    LONG *shown = (LONG *)inst, t = now();
    if (t == *shown) return 0;
    *shown = t;
    return 1;
}

ULONG mcdock_click(ULONG inst) {
    return MCDOCK_CLICK_OPEN;
}

struct Date { LONG year, month, day, weekday; };

/* ds_Days counts from 1 January 1978, a Sunday. */
static void date_of(LONG days, struct Date *d) {
    LONG z = days + 2922 + 719468;
    LONG era = z / 146097, doe = z - era * 146097;
    LONG yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    LONG doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    LONG mp = (5 * doy + 2) / 153;

    d->day = doy - (153 * mp + 2) / 5 + 1;
    d->month = mp < 10 ? mp + 3 : mp - 9;
    d->year = yoe + era * 400 + (d->month <= 2);
    d->weekday = days % 7;
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    static const char *const month[12] = {
        "STY", "LUT", "MAR", "KWI", "MAJ", "CZE", "LIP", "SIE", "WRZ", "PAZ", "LIS", "GRU"
    };
    static const char *const month_en[12] = {
        "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
    };
    struct Date d;
    char num[3];

    date_of(*(LONG *)inst, &d);
    md_round_rect(c, 18, 22, 238, 242, 34, 0xFF8A8D93);
    md_round_rect(c, 22, 26, 234, 238, 30, 0xFFFDFDFB);
    md_round_rect(c, 22, 26, 234, 100, 30, 0xFFD23B30);
    md_round_rect(c, 22, 72, 234, 100, 0, 0xFFD23B30);
    md_round_rect(c, 66, 6, 86, 48, 10, 0xFF4A4D55);
    md_round_rect(c, 170, 6, 190, 48, 10, 0xFF4A4D55);
    md_text(c, 128, 68, 46, (g_polish ? month : month_en)[d.month - 1], 0xFFFFFFFF);
    num[0] = (char)('0' + d.day / 10);
    num[1] = (char)('0' + d.day % 10);
    num[2] = '\0';
    md_text(c, 128, 171, 112, d.day < 10 ? num + 1 : num, 0xFF25272C);
}

static void add(char *buf, ULONG size, const char *s) {
    ULONG n = 0;
    while (buf[n]) n++;
    while (*s && n + 1 < size) buf[n++] = *s++;
    buf[n] = '\0';
}

static void add_number(char *buf, ULONG size, LONG v) {
    char t[8];
    int i = 7;
    t[7] = '\0';
    do {
        t[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v && i);
    add(buf, size, t + i);
}

/* ISO 8859-2 */
void mcdock_text(ULONG inst, char *buf, ULONG size) {
    static const char *const day[7] = {
        "niedziela", "poniedzia\xb3" "ek", "wtorek", "\xb6roda", "czwartek",
        "pi\xb1tek", "sobota"
    };
    static const char *const month[12] = {
        "stycznia", "lutego", "marca", "kwietnia", "maja", "czerwca", "lipca",
        "sierpnia", "wrze\xb6nia", "pa\xbc" "dziernika", "listopada", "grudnia"
    };
    static const char *const day_en[7] = {
        "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
    };
    static const char *const month_en[12] = {
        "January", "February", "March", "April", "May", "June", "July",
        "August", "September", "October", "November", "December"
    };
    struct Date d;

    if (!size) return;
    date_of(*(LONG *)inst, &d);
    buf[0] = '\0';
    add(buf, size, (g_polish ? day : day_en)[d.weekday]);
    add(buf, size, ", ");
    add_number(buf, size, d.day);
    add(buf, size, " ");
    add(buf, size, (g_polish ? month : month_en)[d.month - 1]);
    add(buf, size, " ");
    add_number(buf, size, d.year);
}
