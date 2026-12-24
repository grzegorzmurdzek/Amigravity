#ifndef MCDOCK_TYPE_H
#define MCDOCK_TYPE_H
#include "mcdock.h"

/* Centred on cx, cy; height: of a capital letter; all in 1/256 of the icon, like md_*().
 * Digits, ":.,-+%/", space and the letters of the names of months; others are left out. */
void mt_text(struct McDockCanvas *c, LONG cx, LONG cy, LONG height, const char *text, ULONG argb);
LONG mt_text_width(const char *text, LONG height);

/* The same with other letters, 4 bits a pixel; NULL: the built-in ones. */
#define MT_COUNT 54
#define MT_MAGIC 0x4D544631UL
typedef struct MtFont {
    ULONG magic, bytes;          /* bytes: of data */
    char  name[64];              /* what it was made from */
    UWORD ysize;
    UWORD height, cap, base;     /* in pixels: of all, of a digit, down to the baseline */
    UWORD width[MT_COUNT];
    ULONG off[MT_COUNT];
    UBYTE data[4];
} MtFont;
UBYTE mt_char(int i);            /* which one each of the MT_COUNT is, in ISO-8859-2 */
void mt_text_in(const MtFont *f, struct McDockCanvas *c, LONG cx, LONG cy, LONG height, const char *text, ULONG argb);
LONG mt_width_in(const MtFont *f, const char *text, LONG height);
#endif
