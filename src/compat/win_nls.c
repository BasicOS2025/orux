/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Win32 collation, adapted from Wine 10.0 kernelbase/locale.c
 *
 * Copyright 1995 Martin von Loewis
 * Copyright 1998 David Lee Lambert
 * Copyright 2000 Julio César Gázquez
 * Copyright 2003 Jon Griffiths
 * Copyright 2005 Dmitry Timoshkov
 * Copyright 2002, 2019 Alexandre Julliard
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * This copy uses GPL v2 under LGPL 2.1 section 3.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include "os.h"
#include "win_nls.h"

typedef uint8_t BYTE;
typedef uint16_t WCHAR;
typedef uint16_t WORD;
typedef uint32_t UINT;
typedef uint32_t DWORD;
typedef bool BOOL;
static const uint16_t cp1252[]={
    0x20ac,0x0081,0x201a,0x0192,0x201e,0x2026,0x2020,0x2021,0x02c6,0x2030,0x0160,0x2039,0x0152,0x008d,0x017d,0x008f,
    0x0090,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,0x02dc,0x2122,0x0161,0x203a,0x0153,0x009d,0x017e,0x0178
};
uint16_t win_ansi_decode(uint8_t byte) {
    return byte>=0x80&&byte<=0x9f?cp1252[byte-0x80]:byte;
}
uint8_t win_ansi_encode(uint16_t unit) {
    if (unit<0x80||(unit>=0xa0&&unit<=0xff)) return (uint8_t)unit;
    for (unsigned i=0;i<sizeof(cp1252)/sizeof(*cp1252);++i)
        if (cp1252[i]==unit) return (uint8_t)(0x80+i);
    return '?';
}
#define TRUE true
#define FALSE false
#define ARRAY_SIZE(array) (sizeof(array)/sizeof(*(array)))
#define min(a,b) ((a)<(b)?(a):(b))
#define max(a,b) ((a)>(b)?(a):(b))

enum {
    NORM_IGNORECASE=0x00000001, NORM_IGNORENONSPACE=0x00000002, NORM_IGNORESYMBOLS=0x00000004,
    SORT_DIGITSASNUMBERS=0x00000008, LINGUISTIC_IGNORECASE=0x00000010,
    LINGUISTIC_IGNOREDIACRITIC=0x00000020, SORT_STRINGSORT=0x00001000,
    NORM_IGNOREKANATYPE=0x00010000, NORM_IGNOREWIDTH=0x00020000,
    NORM_LINGUISTIC_CASING=0x08000000, NORM_JAPANESE_ARABIC_HEBREW=0x10000000,
    LOCALE_USE_CP_ACP=0x40000000
};

struct sortguid
{
    uint8_t id[16];    /* sort GUID */
    UINT  flags;       /* flags */
    UINT  compr;       /* offset to compression table */
    UINT  except;      /* exception table offset in sortkey table */
    UINT  ling_except; /* exception table offset for linguistic casing */
    UINT  casemap;     /* linguistic casemap table offset */
};

/* flags for sortguid */
#define FLAG_HAS_3_BYTE_WEIGHTS 0x01
#define FLAG_REVERSEDIACRITICS  0x10
#define FLAG_DOUBLECOMPRESSION  0x20
#define FLAG_INVERSECASING      0x40

struct sort_expansion
{
    WCHAR exp[2];
};

struct jamo_sort
{
    BYTE is_old;
    BYTE leading;
    BYTE vowel;
    BYTE trailing;
    BYTE weight;
    BYTE pad[3];
};

struct sort_compression
{
    UINT  offset;
    WCHAR minchar, maxchar;
    WORD  len[8];
};

static inline int compression_size( int len ) { return 2 + len + (len & 1); }

union char_weights
{
    UINT val;
    struct { BYTE primary, script, diacritic, _case; };
};

/* bits for case weights */
#define CASE_FULLWIDTH   0x01  /* full width kana (vs. half width) */
#define CASE_FULLSIZE    0x02  /* full size kana (vs. small) */
#define CASE_SUBSCRIPT   0x08  /* sub/super script */
#define CASE_UPPER       0x10  /* upper case */
#define CASE_KATAKANA    0x20  /* katakana (vs. hiragana) */
#define CASE_COMPR_2     0x40  /* compression exists for >= 2 chars */
#define CASE_COMPR_4     0x80  /* compression exists for >= 4 chars */
#define CASE_COMPR_6     0xc0  /* compression exists for >= 6 chars */

enum sortkey_script
{
    SCRIPT_UNSORTABLE = 0,
    SCRIPT_NONSPACE_MARK = 1,
    SCRIPT_EXPANSION = 2,
    SCRIPT_EASTASIA_SPECIAL = 3,
    SCRIPT_JAMO_SPECIAL = 4,
    SCRIPT_EXTENSION_A = 5,
    SCRIPT_PUNCTUATION = 6,
    SCRIPT_SYMBOL_1 = 7,
    SCRIPT_SYMBOL_2 = 8,
    SCRIPT_SYMBOL_3 = 9,
    SCRIPT_SYMBOL_4 = 10,
    SCRIPT_SYMBOL_5 = 11,
    SCRIPT_SYMBOL_6 = 12,
    SCRIPT_DIGIT = 13,
    SCRIPT_LATIN = 14,
    SCRIPT_GREEK = 15,
    SCRIPT_CYRILLIC = 16,
    SCRIPT_KANA = 34,
    SCRIPT_HEBREW = 40,
    SCRIPT_ARABIC = 41,
    SCRIPT_PUA_FIRST = 169,
    SCRIPT_PUA_LAST = 175,
    SCRIPT_CJK_FIRST = 192,
    SCRIPT_CJK_LAST = 239,
};


struct locale_sort { uint32_t id, index; };
static struct {
    const UINT *keys;
    const struct sortguid *guids;
    const struct sort_expansion *expansions;
    const struct sort_compression *compressions;
    const WCHAR *compr_data;
    const struct jamo_sort *jamo;
    const struct locale_sort *locales;
    const WORD *uppercase,*lowercase,*ctypes;
    const BYTE *ctype_idx;
    unsigned compr_count, locale_count, default_sort;
} sort;

extern const uint8_t _binary_wine_sort_nls_xz_start[], _binary_wine_sort_nls_xz_end[];
enum { NLS_DATA_BYTES=3328*1024, NLS_COMPARISON_BYTES=1024*1024 };
/* Windows-only data must not enlarge the cold Linux/LXQt kernel footprint.
 * Allocate from the bounded physical workspace only when a real NLS call
 * uses it. Keep successful immutable tables resident for subsequent calls. */
static uint8_t *nls_data,*comparison_workspace;
static size_t workspace_used;
static bool workspace_exhausted,sort_no_memory;

static bool init_sort_data(void)
{
    if (sort.keys) return true;
    sort_no_memory=false;
    if(!nls_data){nls_data=win_nls_storage_allocate(NLS_DATA_BYTES);if(!nls_data){sort_no_memory=true;return false;}}
    size_t size = unxz(_binary_wine_sort_nls_xz_start,
                        (size_t)(_binary_wine_sort_nls_xz_end-_binary_wine_sort_nls_xz_start),
                        nls_data,NLS_DATA_BYTES);
    if (size < 16) goto fail;
    unsigned tables = le32(nls_data), locales = le32(nls_data+4);
    unsigned count = le32(nls_data+8), default_sort = le32(nls_data+12);
    if (tables < 16+65536*4 || tables > size || locales > size || locales < tables ||
        (tables | locales) & 3 || count > (size-locales)/sizeof(struct locale_sort)) goto fail;

    const UINT *table = (const UINT *)(nls_data+tables);
    const uint8_t *end = nls_data+locales;
    if (end-(const uint8_t *)table < 8) goto fail;
    unsigned guid_count = table[1];
    if (default_sort >= guid_count || guid_count > (size_t)(end-(const uint8_t *)(table+2))/sizeof(struct sortguid))
        goto fail;
    sort.guids = (const struct sortguid *)(table+2);

    table = (const UINT *)(sort.guids+guid_count);
    if (end-(const uint8_t *)table < 4 ||
        *table > (size_t)(end-(const uint8_t *)(table+1))/sizeof(struct sort_expansion)) goto fail;
    sort.expansions = (const struct sort_expansion *)(table+1);
    table = (const UINT *)(sort.expansions+*table);

    if (end-(const uint8_t *)table < 4 || !*table ||
        *table > (size_t)(end-(const uint8_t *)(table+1))/sizeof(struct sort_compression)) goto fail;
    sort.compr_count = *table;
    sort.compressions = (const struct sort_compression *)(table+1);
    sort.compr_data = (const WCHAR *)(sort.compressions+sort.compr_count);
    const struct sort_compression *last = sort.compressions+sort.compr_count-1;
    unsigned words = last->offset;
    if (words > (size_t)(end-(const uint8_t *)sort.compr_data)/2) goto fail;
    for (unsigned i=0;i<7;++i) words += last->len[i]*compression_size(i+2);
    if ((words & 1) || words > (size_t)(end-(const uint8_t *)sort.compr_data)/2) goto fail;
    table = (const UINT *)(sort.compr_data+words);
    if (end-(const uint8_t *)table < 8 || table[0]/2 > (size_t)(end-(const uint8_t *)(table+2))/4)
        goto fail;
    sort.jamo = (const struct jamo_sort *)(table+2+table[0]/2);
    sort.locales = (const struct locale_sort *)(nls_data+locales);
    size_t uppercase = locales+count*sizeof(*sort.locales);
    if (size-uppercase < 256*sizeof(WORD)) goto fail;
    const WORD *cases=(const WORD *)(nls_data+uppercase);
    size_t case_words=(size-uppercase)/2;
    if (*cases<257||*cases>=case_words) goto fail;
    sort.uppercase=cases+1;
    case_words-=*cases;
    cases+=*cases;
    if (*cases<257||*cases>=case_words) goto fail;
    sort.lowercase=cases+1;
    case_words-=*cases;
    cases+=*cases;
    if (case_words<2||cases[1]+2u+512u>case_words*2) goto fail;
    sort.ctypes=cases+2;
    sort.ctype_idx=(const BYTE *)cases+cases[1]+2;
    sort.locale_count = count;
    sort.default_sort = default_sort;
    sort.keys = (const UINT *)(nls_data+16);
    return true;
fail:
    win_nls_storage_release(nls_data,NLS_DATA_BYTES);
    nls_data=NULL;
    memset(&sort,0,sizeof(sort));
    return false;
}

static const struct sortguid *locale_sort_for(uint32_t locale)
{
    if (locale == 0 || locale == 0x0400 || locale == 0x0800 ||
        locale == 0x0c00 || locale == 0x1000 || locale == 0x1400)
        locale = windows_locale_id(current_option(false));
    if (locale == 0x007f) return &sort.guids[sort.default_sort];
    unsigned lo = 0, hi = sort.locale_count;
    while (lo < hi)
    {
        unsigned mid = lo+(hi-lo)/2;
        if (sort.locales[mid].id == locale) return &sort.guids[sort.locales[mid].index];
        if (sort.locales[mid].id < locale) lo = mid+1;
        else hi = mid;
    }
    return NULL;
}

static void *comparison_alloc(size_t length)
{
    size_t start = (workspace_used+7) & ~(size_t)7;
    if (start > NLS_COMPARISON_BYTES || length > NLS_COMPARISON_BYTES-start)
    {
        workspace_exhausted = true;
        return NULL;
    }
    if(!comparison_workspace){
        comparison_workspace=win_nls_storage_allocate(NLS_COMPARISON_BYTES);
        if(!comparison_workspace){workspace_exhausted=true;return NULL;}
    }
    workspace_used = start+length;
    return comparison_workspace+start;
}

static int compare_units(const WCHAR *first,const WCHAR *second,unsigned length)
{
    for (unsigned i=0;i<length;++i)
    {
        if (first[i] != second[i]) return (int)first[i]-(int)second[i];
        if (!first[i]) break;
    }
    return 0;
}

static union char_weights get_char_weights( WCHAR c, UINT except )
{
    union char_weights ret;

    ret.val = except ? sort.keys[sort.keys[except + (c >> 8)] + (c & 0xff)] : sort.keys[c];
    return ret;
}

struct sortkey
{
    BYTE *buf;
    UINT  size;     /* buffer size */
    UINT  max;      /* max possible size */
    UINT  len;      /* current key length */
};

static void append_sortkey( struct sortkey *key, BYTE val )
{
    if (key->len >= key->max) return;
    if (key->len >= key->size)
    {
        BYTE *grown = comparison_alloc(key->max);
        if (!grown) return;
        if (key->len) memcpy(grown,key->buf,key->len);
        key->buf = grown;
        key->size = key->max;
    }
    key->buf[key->len++] = val;
}

static void reverse_sortkey( struct sortkey *key )
{
    unsigned i;

    for (i = 0; i < key->len / 2; i++)
    {
        BYTE tmp = key->buf[key->len - i - 1];
        key->buf[key->len - i - 1] = key->buf[i];
        key->buf[i] = tmp;
    }
}

static int compare_sortkeys( const struct sortkey *key1, const struct sortkey *key2, BOOL shorter_wins )
{
    unsigned common = min( key1->len, key2->len );
    int ret = common ? memcmp( key1->buf, key2->buf, common ) : 0;
    if (!ret) ret = shorter_wins ? (int)key2->len - (int)key1->len : (int)key1->len - (int)key2->len;
    return ret;
}

static void append_normal_weights( const struct sortguid *sortid, struct sortkey *key_primary,
                                   struct sortkey *key_diacritic, struct sortkey *key_case,
                                   union char_weights weights, DWORD flags )
{
    append_sortkey( key_primary, weights.script );
    append_sortkey( key_primary, weights.primary );

    if ((weights.script >= SCRIPT_PUA_FIRST && weights.script <= SCRIPT_PUA_LAST) ||
        ((sortid->flags & FLAG_HAS_3_BYTE_WEIGHTS) &&
         (weights.script >= SCRIPT_CJK_FIRST && weights.script <= SCRIPT_CJK_LAST)))
    {
        append_sortkey( key_primary, weights.diacritic );
        append_sortkey( key_case, weights._case );
        return;
    }
    if (weights.script <= SCRIPT_ARABIC && weights.script != SCRIPT_HEBREW)
    {
        if (flags & LINGUISTIC_IGNOREDIACRITIC) weights.diacritic = 2;
        if (flags & LINGUISTIC_IGNORECASE) weights._case = 2;
    }
    append_sortkey( key_diacritic, weights.diacritic );
    append_sortkey( key_case, weights._case );
}

static void append_nonspace_weights( struct sortkey *key, union char_weights weights, DWORD flags )
{
    if (flags & LINGUISTIC_IGNOREDIACRITIC) weights.diacritic = 2;
    if (key->len) key->buf[key->len - 1] += weights.diacritic;
    else append_sortkey( key, weights.diacritic );
}

static void append_expansion_weights( const struct sortguid *sortid, struct sortkey *key_primary,
                                      struct sortkey *key_diacritic, struct sortkey *key_case,
                                      union char_weights weights, DWORD flags )
{
    if (weights.script == SCRIPT_UNSORTABLE) return;
    if (weights.script == SCRIPT_NONSPACE_MARK)
    {
        append_nonspace_weights( key_diacritic, weights, flags );
        return;
    }
    append_normal_weights( sortid, key_primary, key_diacritic, key_case, weights, flags );
}

static const UINT *find_compression( const WCHAR *src, const WCHAR *table, int count, int len )
{
    int elem_size = compression_size( len ), min = 0, max = count - 1;

    while (min <= max)
    {
        int pos = (min + max) / 2;
        int res = compare_units( src, table + pos * elem_size, len );
        if (!res) return (const UINT *)(table + (pos + 1) * elem_size) - 1;
        if (res > 0) min = pos + 1;
        else max = pos - 1;
    }
    return NULL;
}

/* find a compression for a char sequence */
/* return the number of extra chars to skip */
static int get_compression_weights( UINT compression, const WCHAR *compr_tables[8],
                                    const WCHAR *src, int srclen, union char_weights *weights )
{
    const struct sort_compression *compr;
    const UINT *ret;
    BYTE size = weights->_case & CASE_COMPR_6;
    int i, maxlen = 1;

    if (compression >= sort.compr_count) return 0;
    compr = sort.compressions + compression;
    if (size == CASE_COMPR_6) maxlen = 8;
    else if (size == CASE_COMPR_4) maxlen = 5;
    else if (size == CASE_COMPR_2) maxlen = 3;
    maxlen = min( maxlen, srclen );
    for (i = 0; i < maxlen; i++) if (src[i] < compr->minchar || src[i] > compr->maxchar) break;
    maxlen = i;
    if (!compr_tables[0])
    {
        compr_tables[0] = sort.compr_data + compr->offset;
        for (i = 1; i < 8; i++)
            compr_tables[i] = compr_tables[i - 1] + compr->len[i - 1] * compression_size( i + 1 );
    }
    for (i = maxlen - 2; i >= 0; i--)
    {
        if (!(ret = find_compression( src, compr_tables[i], compr->len[i], i + 2 ))) continue;
        weights->val = *ret;
        return i + 1;
    }
    return 0;
}

/* get the zero digit for the digit character range that contains 'ch' */
static WCHAR get_digit_zero_char( WCHAR ch )
{
    static const WCHAR zeroes[] =
    {
        0x0030, 0x0660, 0x06f0, 0x0966, 0x09e6, 0x0a66, 0x0ae6, 0x0b66, 0x0be6, 0x0c66,
        0x0ce6, 0x0d66, 0x0e50, 0x0ed0, 0x0f20, 0x1040, 0x1090, 0x17e0, 0x1810, 0x1946,
        0x1bb0, 0x1c40, 0x1c50, 0xa620, 0xa8d0, 0xa900, 0xaa50, 0xff10
    };
    int min = 0, max = ARRAY_SIZE( zeroes ) - 1;

    while (min <= max)
    {
        int pos = (min + max) / 2;
        if (zeroes[pos] <= ch && zeroes[pos] + 9 >= ch) return zeroes[pos];
        if (zeroes[pos] < ch) min = pos + 1;
        else max = pos - 1;
    }
    return 0;
}

/* append weights for digits when using SORT_DIGITSASNUMBERS */
/* return the number of extra chars to skip */
static int append_digit_weights( struct sortkey *key, const WCHAR *src, UINT srclen )
{
    UINT i, zero, len, lzero;
    BYTE val, values[19];

    if (!(zero = get_digit_zero_char( *src ))) return -1;

    values[0] = *src - zero;
    for (len = 1; len < ARRAY_SIZE(values) && len < srclen; len++)
    {
        if (src[len] < zero || src[len] > zero + 9) break;
        values[len] = src[len] - zero;
    }
    for (lzero = 0; lzero < len; lzero++) if (values[lzero]) break;

    append_sortkey( key, SCRIPT_DIGIT );
    append_sortkey( key, 2 );
    append_sortkey( key, 2 + len - lzero );
    for (i = lzero, val = 2; i < len; i++)
    {
        if ((len - i) % 2) append_sortkey( key, (val << 4) + values[i] + 2 );
        else val = values[i] + 2;
    }
    append_sortkey( key, 0xfe - lzero );
    return len - 1;
}

/* append the extra weights for kana prolonged sound / repeat marks */
static int append_extra_kana_weights( struct sortkey keys[4], const WCHAR *src, int pos, UINT except,
                                      BYTE case_mask, union char_weights *weights )
{
    BYTE extra1 = 3, case_weight = weights->_case;

    if (weights->primary <= 1)
    {
        while (pos > 0)
        {
            union char_weights prev = get_char_weights( src[--pos], except );
            if (prev.script == SCRIPT_UNSORTABLE || prev.script == SCRIPT_NONSPACE_MARK) continue;
            if (prev.script == SCRIPT_EXPANSION) return 0;
            if (prev.script != SCRIPT_EASTASIA_SPECIAL)
            {
                *weights = prev;
                return 1;
            }
            if (prev.primary <= 1) continue;

            case_weight = prev._case & case_mask;
            if (weights->primary == 1)  /* prolonged sound mark */
            {
                prev.primary &= 0x87;
                case_weight &= ~CASE_FULLWIDTH;
                case_weight |= weights->_case & CASE_FULLWIDTH;
            }
            extra1 = 4 + weights->primary;
            weights->primary = prev.primary;
            goto done;
        }
        return 0;
    }
done:
    append_sortkey( &keys[0], 0xc4 | (case_weight & CASE_FULLSIZE) );
    append_sortkey( &keys[1], extra1 );
    append_sortkey( &keys[2], 0xc4 | (case_weight & CASE_KATAKANA) );
    append_sortkey( &keys[3], 0xc4 | (case_weight & CASE_FULLWIDTH) );
    weights->script = SCRIPT_KANA;
    return 1;
}


#define HANGUL_SBASE  0xac00
#define HANGUL_LCOUNT 19
#define HANGUL_VCOUNT 21
#define HANGUL_TCOUNT 28

static int append_hangul_weights( struct sortkey *key, const WCHAR *src, int srclen, UINT except )
{
    int leading_idx = 0x115f - 0x1100;  /* leading filler */
    int vowel_idx = 0x1160 - 0x1100;  /* vowel filler */
    int trailing_idx = -1;
    BYTE leading_off, vowel_off, trailing_off;
    union char_weights weights;
    WCHAR composed;
    BYTE filler_mask = 0;
    int pos = 0;

    /* leading */
    if (src[pos] >= 0x1100 && src[pos] <= 0x115f) leading_idx = src[pos++] - 0x1100;
    else if (src[pos] >= 0xa960 && src[pos] <= 0xa97c) leading_idx = src[pos++] - (0xa960 - 0x100);

    /* vowel */
    if (srclen > pos)
    {
        if (src[pos] >= 0x1160 && src[pos] <= 0x11a7) vowel_idx = src[pos++] - 0x1100;
        else if (src[pos] >= 0xd7b0 && src[pos] <= 0xd7c6) vowel_idx = src[pos++] - (0xd7b0 - 0x11d);
    }

    /* trailing */
    if (srclen > pos)
    {
        if (src[pos] >= 0x11a8 && src[pos] <= 0x11ff) trailing_idx = src[pos++] - 0x1100;
        else if (src[pos] >= 0xd7cb && src[pos] <= 0xd7fb) trailing_idx = src[pos++] - (0xd7cb - 0x134);
    }

    if (!sort.jamo[leading_idx].is_old && !sort.jamo[vowel_idx].is_old &&
        (trailing_idx == -1 || !sort.jamo[trailing_idx].is_old))
    {
        /* not old Hangul, only use leading char; vowel and trailing will be handled in the next pass */
        pos = 1;
        vowel_idx = 0x1160 - 0x1100;
        trailing_idx = -1;
    }

    leading_off = max( sort.jamo[leading_idx].leading, sort.jamo[vowel_idx].leading );
    vowel_off = max( sort.jamo[leading_idx].vowel, sort.jamo[vowel_idx].vowel );
    trailing_off = max( sort.jamo[leading_idx].trailing, sort.jamo[vowel_idx].trailing );
    if (trailing_idx != -1) trailing_off = max( trailing_off, sort.jamo[trailing_idx].trailing );
    composed = HANGUL_SBASE + (leading_off * HANGUL_VCOUNT + vowel_off) * HANGUL_TCOUNT + trailing_off;

    if (leading_idx == 0x115f - 0x1100 || vowel_idx == 0x1160 - 0x1100)
    {
        filler_mask = 0x80;
        composed--;
    }
    if (composed < HANGUL_SBASE) composed = 0x3260;

    weights = get_char_weights( composed, except );
    append_sortkey( key, weights.script );
    append_sortkey( key, weights.primary );
    append_sortkey( key, 0xff );
    append_sortkey( key, sort.jamo[leading_idx].weight | filler_mask );
    append_sortkey( key, 0xff );
    append_sortkey( key, sort.jamo[vowel_idx].weight );
    append_sortkey( key, 0xff );
    append_sortkey( key, trailing_idx != -1 ? sort.jamo[trailing_idx].weight : 2 );
    return pos - 1;
}

struct sortkey_state
{
    struct sortkey         key_primary;
    struct sortkey         key_diacritic;
    struct sortkey         key_case;
    struct sortkey         key_special;
    struct sortkey         key_extra[4];
    UINT                   primary_pos;
    BYTE                   buffer[3 * 128];
};

static void init_sortkey_state( struct sortkey_state *s, DWORD flags, UINT srclen,
                                BYTE *primary_buf, UINT primary_size )
{
    /* buffer for secondary weights */
    BYTE *secondary_buf = s->buffer;
    UINT secondary_size;

    memset( s, 0, offsetof( struct sortkey_state, buffer ));

    s->key_primary.buf  = primary_buf;
    s->key_primary.size = primary_size;

    if (!(flags & NORM_IGNORENONSPACE))  /* reserve space for diacritics */
    {
        secondary_size = sizeof(s->buffer) / 3;
        s->key_diacritic.buf = secondary_buf;
        s->key_diacritic.size = secondary_size;
        secondary_buf += secondary_size;
    }
    else secondary_size = sizeof(s->buffer) / 2;

    s->key_case.buf = secondary_buf;
    s->key_case.size = secondary_size;
    s->key_special.buf = secondary_buf + secondary_size;
    s->key_special.size = secondary_size;

    s->key_primary.max = srclen * 8;
    s->key_case.max = srclen * 3;
    s->key_special.max = srclen * 4;
    s->key_extra[2].max = s->key_extra[3].max = srclen;
    if (!(flags & NORM_IGNORENONSPACE))
    {
        s->key_diacritic.max = srclen * 3;
        s->key_extra[0].max = s->key_extra[1].max = srclen;
    }
}

static BOOL remove_unneeded_weights( const struct sortguid *sortid, struct sortkey_state *s )
{
    const BYTE ignore[4] = { 0xc4 | CASE_FULLSIZE, 0x03, 0xc4 | CASE_KATAKANA, 0xc4 | CASE_FULLWIDTH };
    int i, j;

    if (sortid->flags & FLAG_REVERSEDIACRITICS) reverse_sortkey( &s->key_diacritic );

    for (i = s->key_diacritic.len; i > 0; i--) if (s->key_diacritic.buf[i - 1] > 2) break;
    s->key_diacritic.len = i;

    for (i = s->key_case.len; i > 0; i--) if (s->key_case.buf[i - 1] > 2) break;
    s->key_case.len = i;

    if (!s->key_extra[2].len) return FALSE;

    for (i = 0; i < 4; i++)
    {
        for (j = s->key_extra[i].len; j > 0; j--) if (s->key_extra[i].buf[j - 1] != ignore[i]) break;
        s->key_extra[i].len = j;
    }
    return TRUE;
}

static int append_weights( const struct sortguid *sortid, DWORD flags,
                           const WCHAR *src, int srclen, int pos, BYTE case_mask, UINT except,
                           const WCHAR *compr_tables[8], struct sortkey_state *s )
{
    union char_weights weights = get_char_weights( src[pos], except );
    WCHAR idx = (weights.val >> 16) & ~(CASE_COMPR_6 << 8);  /* expansion index */
    int ret = 1;

    if (weights._case & CASE_COMPR_6)
        ret += get_compression_weights( sortid->compr, compr_tables, src + pos, srclen - pos, &weights );

    weights._case &= case_mask;

    switch (weights.script)
    {
    case SCRIPT_UNSORTABLE:
        break;

    case SCRIPT_NONSPACE_MARK:
        append_nonspace_weights( &s->key_diacritic, weights, flags );
        break;

    case SCRIPT_EXPANSION:
        while (weights.script == SCRIPT_EXPANSION)
        {
            weights = get_char_weights( sort.expansions[idx].exp[0], except );
            weights._case &= case_mask;
            append_expansion_weights( sortid, &s->key_primary, &s->key_diacritic,
                                      &s->key_case, weights, flags );
            weights = get_char_weights( sort.expansions[idx].exp[1], except );
            idx = weights.val >> 16;
            weights._case &= case_mask;
        }
        append_expansion_weights( sortid, &s->key_primary, &s->key_diacritic,
                                  &s->key_case, weights, flags );
        break;

    case SCRIPT_EASTASIA_SPECIAL:
        if (!append_extra_kana_weights( s->key_extra, src, pos, except, case_mask, &weights ))
        {
            append_sortkey( &s->key_primary, 0xff );
            append_sortkey( &s->key_primary, 0xff );
            break;
        }
        weights._case = 2;
        append_normal_weights( sortid, &s->key_primary, &s->key_diacritic, &s->key_case, weights, flags );
        break;

    case SCRIPT_JAMO_SPECIAL:
        ret += append_hangul_weights( &s->key_primary, src + pos, srclen - pos, except );
        append_sortkey( &s->key_diacritic, 2 );
        append_sortkey( &s->key_case, 2 );
        break;

    case SCRIPT_EXTENSION_A:
        append_sortkey( &s->key_primary, 0xfd );
        append_sortkey( &s->key_primary, 0xff );
        append_sortkey( &s->key_primary, weights.primary );
        append_sortkey( &s->key_primary, weights.diacritic );
        append_sortkey( &s->key_diacritic, 2 );
        append_sortkey( &s->key_case, 2 );
        break;

    case SCRIPT_PUNCTUATION:
        if (flags & NORM_IGNORESYMBOLS) break;
        if (!(flags & SORT_STRINGSORT))
        {
            short len = -((s->key_primary.len + s->primary_pos) / 2) - 1;
            if (flags & LINGUISTIC_IGNORECASE) weights._case = 2;
            if (flags & LINGUISTIC_IGNOREDIACRITIC) weights.diacritic = 2;
            append_sortkey( &s->key_special, len >> 8 );
            append_sortkey( &s->key_special, len & 0xff );
            append_sortkey( &s->key_special, weights.primary );
            append_sortkey( &s->key_special, weights._case | (weights.diacritic << 3) );
            break;
        }
        /* fall through */
    case SCRIPT_SYMBOL_1:
    case SCRIPT_SYMBOL_2:
    case SCRIPT_SYMBOL_3:
    case SCRIPT_SYMBOL_4:
    case SCRIPT_SYMBOL_5:
    case SCRIPT_SYMBOL_6:
        if (flags & NORM_IGNORESYMBOLS) break;
        append_sortkey( &s->key_primary, weights.script );
        append_sortkey( &s->key_primary, weights.primary );
        append_sortkey( &s->key_diacritic, weights.diacritic );
        append_sortkey( &s->key_case, weights._case );
        break;

    case SCRIPT_DIGIT:
        if (flags & SORT_DIGITSASNUMBERS)
        {
            int len = append_digit_weights( &s->key_primary, src + pos, srclen - pos );
            if (len >= 0)
            {
                ret += len;
                append_sortkey( &s->key_diacritic, weights.diacritic );
                append_sortkey( &s->key_case, weights._case );
                break;
            }
        }
        /* fall through */
    default:
        append_normal_weights( sortid, &s->key_primary, &s->key_diacritic, &s->key_case, weights, flags );
        break;
    }

    return ret;
}

/* implementation of CompareStringEx */
static int compare_string( const struct sortguid *sortid, DWORD flags,
                           const WCHAR *src1, int srclen1, const WCHAR *src2, int srclen2 )
{
    struct sortkey_state s1;
    struct sortkey_state s2;
    BYTE primary1[32];
    BYTE primary2[32];
    int i, ret, len, pos1 = 0, pos2 = 0;
    BOOL have_extra1, have_extra2;
    BYTE case_mask = 0x3f;
    UINT except = sortid->except;
    const WCHAR *compr_tables[8];

    compr_tables[0] = NULL;
    if (flags & NORM_IGNORECASE) case_mask &= ~(CASE_UPPER | CASE_SUBSCRIPT);
    if (flags & NORM_IGNOREWIDTH) case_mask &= ~CASE_FULLWIDTH;
    if (flags & NORM_IGNOREKANATYPE) case_mask &= ~CASE_KATAKANA;
    if ((flags & NORM_LINGUISTIC_CASING) && except && sortid->ling_except) except = sortid->ling_except;

    init_sortkey_state( &s1, flags, srclen1, primary1, sizeof(primary1) );
    init_sortkey_state( &s2, flags, srclen2, primary2, sizeof(primary2) );

    while (pos1 < srclen1 || pos2 < srclen2)
    {
        while (pos1 < srclen1 && !s1.key_primary.len)
            pos1 += append_weights( sortid, flags, src1, srclen1, pos1,
                                    case_mask, except, compr_tables, &s1 );

        while (pos2 < srclen2 && !s2.key_primary.len)
            pos2 += append_weights( sortid, flags, src2, srclen2, pos2,
                                    case_mask, except, compr_tables, &s2 );

        if (!(len = min( s1.key_primary.len, s2.key_primary.len ))) break;
        if ((ret = memcmp( s1.key_primary.buf, s2.key_primary.buf, len ))) goto done;
        memmove( s1.key_primary.buf, s1.key_primary.buf + len, s1.key_primary.len - len );
        memmove( s2.key_primary.buf, s2.key_primary.buf + len, s2.key_primary.len - len );
        s1.key_primary.len -= len;
        s2.key_primary.len -= len;
        s1.primary_pos += len;
        s2.primary_pos += len;
    }

    if ((ret = (int)s1.key_primary.len - (int)s2.key_primary.len)) goto done;

    have_extra1 = remove_unneeded_weights( sortid, &s1 );
    have_extra2 = remove_unneeded_weights( sortid, &s2 );

    if ((ret = compare_sortkeys( &s1.key_diacritic, &s2.key_diacritic, FALSE ))) goto done;
    if ((ret = compare_sortkeys( &s1.key_case, &s2.key_case, FALSE ))) goto done;

    if (have_extra1 && have_extra2)
    {
        for (i = 0; i < 4; i++)
            if ((ret = compare_sortkeys( &s1.key_extra[i], &s2.key_extra[i], i != 1 ))) goto done;
    }
    else if ((ret = have_extra1 - have_extra2)) goto done;

    ret = compare_sortkeys( &s1.key_special, &s2.key_special, FALSE );

done:
    return ret;
}


static const WCHAR *guest_string(const struct win_guest *guest, uint64_t addr, int32_t *length, uint32_t *error)
{
    const uint8_t *source;
    unsigned count = *length < 0 ? 0 : (unsigned)*length;
    if (!addr) return NULL;
    if (*length < 0)
    {
        for (;; ++count)
        {
            uint64_t offset = (uint64_t)count*2;
            if (addr > UINT64_MAX-offset) return NULL;
            source = win_guest_input(guest,addr+offset,2);
            if (!source) return NULL;
            if (!le16(source)) break;
            if (count >= NLS_COMPARISON_BYTES/2)
            {
                *error = 8; /* ERROR_NOT_ENOUGH_MEMORY */
                return NULL;
            }
        }
    }
    if (count > NLS_COMPARISON_BYTES/2)
    {
        *error = 8;
        return NULL;
    }
    source = win_guest_input(guest,addr,(size_t)count*2);
    if (!source) return NULL;
    WCHAR *text = comparison_alloc((size_t)count*2);
    if (!text)
    {
        *error = 8;
        return NULL;
    }
    for (unsigned i=0;i<count;++i) text[i] = le16(source+2*i);
    *length = (int32_t)count;
    return text;
}

static WCHAR uppercase(WCHAR unit)
{
    const WORD *table=sort.uppercase;
    return unit+table[table[table[unit>>8]+((unit>>4)&15)]+(unit&15)];
}

bool win_nls_upper(uint16_t *unit)
{
    if (!init_sort_data()) return false;
    *unit=uppercase(*unit);
    return true;
}

static int compare_ordinal(const WCHAR *first,unsigned length1,const WCHAR *second,unsigned length2,bool fold)
{
    for (unsigned i=0;i<min(length1,length2);++i)
    {
        WCHAR a=first[i], b=second[i];
        if (fold)
        {
            a=uppercase(a);
            b=uppercase(b);
        }
        if (a!=b) return (int)a-(int)b;
    }
    return (int)length1-(int)length2;
}

uint64_t win_compare_string(const struct win_guest *guest,const uint64_t *args,bool ordinal,uint32_t *error)
{
    const uint32_t valid_flags = NORM_IGNORECASE | NORM_IGNORENONSPACE | NORM_IGNORESYMBOLS |
        SORT_STRINGSORT | NORM_IGNOREKANATYPE | NORM_IGNOREWIDTH | NORM_LINGUISTIC_CASING |
        LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC | SORT_DIGITSASNUMBERS |
        NORM_JAPANESE_ARABIC_HEBREW | LOCALE_USE_CP_ACP;
    uint32_t flags = ordinal ? 0 : (uint32_t)args[1];
    if (flags & ~valid_flags)
    {
        *error = 1004; /* ERROR_INVALID_FLAGS */
        return 0;
    }
    if (!init_sort_data())
    {
        *error = sort_no_memory?8:13; /* ERROR_NOT_ENOUGH_MEMORY or ERROR_INVALID_DATA */
        return 0;
    }
    const struct sortguid *locale = ordinal ? NULL : locale_sort_for((uint32_t)args[0]);
    if (!ordinal && !locale)
    {
        *error = 87; /* ERROR_INVALID_PARAMETER */
        return 0;
    }
    workspace_used = 0;
    workspace_exhausted = false;
    const uint64_t *pair = args+(ordinal ? 0 : 2);
    int32_t length1 = (int32_t)pair[1], length2 = (int32_t)pair[3];
    uint32_t failure = 87;
    const WCHAR *first = guest_string(guest,pair[0],&length1,&failure);
    const WCHAR *second = first ? guest_string(guest,pair[2],&length2,&failure) : NULL;
    if (!second)
    {
        *error = failure;
        return 0;
    }
    int result = ordinal ? compare_ordinal(first,length1,second,length2,(uint32_t)args[4]!=0) :
                           compare_string(locale,flags,first,length1,second,length2);
    if (workspace_exhausted)
    {
        *error = 8;
        return 0;
    }
    return result < 0 ? 1 : result > 0 ? 3 : 2;
}

/* Wine kernelbase/locale.c: get_char_type, using the packed CTYPE index. */
static WORD character_type(unsigned type,WCHAR ch)
{
    const BYTE *idx=sort.ctype_idx;
    unsigned high=le16(idx+2*(ch>>8));
    unsigned low=le16(idx+high+2*((ch>>4)&15));
    return sort.ctypes[3*idx[low+(ch&15)]+type/2];
}

unsigned win_classify(const struct win_guest *guest,const uint64_t *a,bool map,uint32_t *error)
{
    unsigned flags=a[map?1:0];
    int32_t count=a[map?3:2];
    bool terminated=count==-1;
    uint64_t dest=a[map?4:3];
    if (!init_sort_data()) { *error=sort_no_memory?8:13; return 0; }
    *error=87;
    if (!count||count< -1) return 0;
    bool turkish=false;
    if (map) {
        if (!locale_sort_for(a[0])||(int32_t)a[5]<0) return 0;
        unsigned mode=flags&~(0x01000000u|LOCALE_USE_CP_ACP);
        if (mode!=0x100&&mode!=0x200) { *error=1004; return 0; }
        unsigned id=a[0];
        if (!id||id==0x400||id==0x800) id=windows_locale_id(current_option(false));
        turkish=(flags&0x01000000u)&&(id&0x3ff)==0x1f;
    } else if (flags!=1&&flags!=2&&flags!=4) return 0;
    workspace_used=0;
    workspace_exhausted=false;
    const WCHAR *src=guest_string(guest,a[map?2:1],&count,error);
    if (!src) return 0;
    unsigned n=(unsigned)count+terminated;
    if (map&&!(uint32_t)a[5]) return n;
    if (map&&(uint32_t)a[5]<n) { *error=122; return 0; }
    BYTE *out=dest?guest->memory(guest->context,dest,2*n):NULL;
    if (!out) return 0;
    for (unsigned i=0;i<n;i++) {
        WCHAR ch=i<(unsigned)count?src[i]:0;
        if (!map) ch=character_type(flags,ch);
        else if (flags&0x200) ch=turkish&&ch=='i'?0x130:uppercase(ch);
        else {
            const WORD *t=sort.lowercase;
            ch=turkish&&ch=='I'?0x131:ch+t[t[t[ch>>8]+((ch>>4)&15)]+(ch&15)];
        }
        memcpy(out+2*i,&ch,2);
    }
    *error=0;
    return map?n:1;
}

int win_lstrcmpi(const struct win_guest *guest,const uint64_t *a,bool wide,uint32_t *error)
{
    if (!a[0]||!a[1]) return !!a[0]-!!a[1];
    if (wide) {
        uint64_t args[]={0x400,NORM_IGNORECASE,a[0],UINT32_MAX,a[1],UINT32_MAX};
        unsigned result=win_compare_string(guest,args,false,error);
        return result?(int)result-2:0;
    }
    if (!init_sort_data()) { *error=sort_no_memory?8:13; return 0; }
    workspace_used=0;
    workspace_exhausted=false;
    WCHAR *text[2];
    unsigned lengths[2]={0};
    for (unsigned j=0;j<2;j++) {
        for (;;) {
            unsigned n=lengths[j];
            if (n>=NLS_COMPARISON_BYTES/2||a[j]>UINT64_MAX-n) { *error=8; return 0; }
            const BYTE *p=win_guest_input(guest,a[j]+n,1);
            if (!p) { *error=87; return 0; }
            if (!*p) break;
            ++lengths[j];
        }
        const BYTE *src=win_guest_input(guest,a[j],lengths[j]+1);
        text[j]=comparison_alloc(2*(lengths[j]+1));
        if (!src||!text[j]) { *error=8; return 0; }
        for (unsigned i=0;i<=lengths[j];i++) text[j][i]=win_ansi_decode(src[i]);
    }
    const struct sortguid *locale=locale_sort_for(0x400);
    if (!locale) { *error=87; return 0; }
    int result=compare_string(locale,NORM_IGNORECASE,text[0],lengths[0],text[1],lengths[1]);
    if (workspace_exhausted) { *error=8; return 0; }
    return (result>0)-(result<0);
}
