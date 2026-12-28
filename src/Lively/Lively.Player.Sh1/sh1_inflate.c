/* ==================================================================== */
/* INFLATE (RFC 1951) + PNG DECODER — in-app GLTF texture decoding        */
/* (self-contained: no zlib dependency; puff-style bit-by-bit decode is   */
/*  fast enough for the room-texture PNG set even on ARM — the three      */
/*  shipped GLBs embed 65 PNGs: THRF9FD 29, DRU0100 11, SPU0401 25, all   */
/*  depth-8 ctype-6 non-interlaced; the W200 decode audit drove all 65    */
/*  through png_decode_rgba byte-identically vs the reference)            */
/* ==================================================================== */
typedef struct {
    const uint8_t *in;  size_t inN, inPos;
    uint32_t bitbuf;    int bitcnt;
    uint8_t *out;       size_t outN, outPos;
    int failed;
} InflateState;

static int inf_bits(InflateState *s, int need) {
    long val = (long)(s->bitbuf & ((1u << need) - 1u));
    int got = s->bitcnt;
    while (got < need) {
        if (s->inPos >= s->inN) { s->failed = 1; return -1; }
        s->bitbuf |= (uint32_t)s->in[s->inPos++] << got;
        got += 8;
    }
    val = (long)(s->bitbuf & (((uint32_t)1 << need) - 1u));
    s->bitbuf >>= need;
    s->bitcnt = got - need;
    /* keep bitbuf small so the (1u<<need) masks above don't overflow:
     * need<=13 for the huffman/extra reads; the stored-block LEN/NLEN
     * reads below use need=16 (the widest — still mask-safe: the fill
     * shifts a byte by got<16 and bitbuf never exceeds 24 bits).     */
    return (int)val;
}

/* canonical Huffman decoder */
/* W111 (perf): the fast peek table. The old huff_decode walked EVERY code
 * bit-by-bit (1 inf_bits call per bit — 68M calls per boot in the profile,
 * the #2 self-time family together with inflate_codes). The table maps a
 * 9-bit PEEK of the unconsumed stream (LSB = next bit, exactly the order
 * inf_bits emits) to {symbol, code length} for every code of length <= 9,
 * built from the same canonical first/index recurrence the walk implements
 * — the fast hit returns the SAME symbol the walk would return at the SAME
 * stream position (codes are prefix-free, so the first <=9-bit match is
 * the match). Patterns the table marks len=0 (codes longer than 9, or the
 * holes of an incomplete tree) and the short-input/EOF cases fall through
 * to the ORIGINAL walk below, so stream positions, symbols and failure/
 * EOF behavior are bit-identical for every input. */
#define INF_FASTB 9
typedef struct { uint8_t len; int16_t sym; } HuffFast;
typedef struct {
    short count[16]; short sym[288];
    HuffFast fast[1u << INF_FASTB];
} Huff;

/* V46 (O1-b): puff.c construct() / zlib inftrees.c acceptance semantics.
 * Returns 0 = complete set (or all-zero: usable, decode fails only if a
 * code is actually requested), negative = over-subscribed (Kraft
 * violation), positive = incomplete residual. Callers reject per the
 * type rules (see inflate_dynamic). */
static int huff_build(Huff *h, const short *lengths, int n) {
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[lengths[i]]++;
    if (h->count[0] == n) {   /* complete, but decode() will fail */
        memset(h->fast, 0, sizeof(h->fast));   /* W111: all-miss table */
        return 0;
    }
    int left = 1;                     /* Kraft residual */
    for (int len = 1; len <= 15; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;    /* over-subscribed -- reject
                                         (the caller never decodes with a
                                         rejected tree; the fast table is
                                         not consulted on this path) */
    }                                 /* left > 0 means incomplete */
    short offs[16];
    offs[0] = offs[1] = 0;
    for (int len = 1; len < 15; len++)
        offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int i = 0; i < n; i++)
        if (lengths[i]) h->sym[offs[lengths[i]]++] = (short)i;
    /* W111 (perf): fill the peek table — see the Huff comment. The
     * recurrence mirrors the walk's first/index evolution exactly, so
     * entry (sym, L) lands on every peek pattern whose low L bits are the
     * bit-reversal of sym's canonical code (the peek's bit 0 is the code's
     * MSB — the first bit the walk consumes). */
    memset(h->fast, 0, sizeof(h->fast));
    {
        int code = 0, off = 0;
        for (int len = 1; len <= INF_FASTB; len++) {
            for (int j = 0; j < h->count[len]; j++) {
                int c = code + j;               /* this symbol's code value */
                int rev = 0;
                for (int b = 0; b < len; b++) { rev = (rev << 1) | (c & 1); c >>= 1; }
                int sym = h->sym[off + j];
                int hiN = 1 << (INF_FASTB - len);
                for (int hi = 0; hi < hiN; hi++) {
                    HuffFast *e = &h->fast[rev | (hi << len)];
                    e->len = (uint8_t)len;
                    e->sym = (int16_t)sym;
                }
            }
            code = (code + h->count[len]) << 1;
            off += h->count[len];
        }
    }
    return left;
}
static int huff_decode(InflateState *s, const Huff *h) {
    /* W111 (perf): refill to >= INF_FASTB bits WITHOUT consuming (the
     * identical refill inf_bits performs internally), then one probe.
     * Only a full-width peek takes the fast path — a short tail (fewer
     * than 9 bits left in the whole stream) defers to the walk, which
     * fails/finishes exactly as before. */
    while (s->bitcnt < INF_FASTB && s->inPos < s->inN) {
        s->bitbuf |= (uint32_t)s->in[s->inPos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    if (s->bitcnt >= INF_FASTB) {
        const HuffFast *e = &h->fast[s->bitbuf & ((1u << INF_FASTB) - 1u)];
        if (e->len) {
            s->bitbuf >>= e->len;
            s->bitcnt -= e->len;
            return e->sym;
        }
    }
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int b = inf_bits(s, 1);
        if (b < 0) return -1;
        code |= b;
        int count = h->count[len];
        if (code - count < first)
            return h->sym[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->failed = 1;
    return -1;
}

static const short LEN_BASE[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const short LEN_EXTRA[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const short DIST_BASE[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const short DIST_EXTRA[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static int inflate_codes(InflateState *s, const Huff *lc, const Huff *dc) {
    for (;;) {
        int sym = huff_decode(s, lc);
        if (sym < 0) return 0;
        if (sym < 256) {
            if (s->outPos >= s->outN) {
                /* W198 (the W176 OOM law, the #917/#985 class): never
                 * assign the grow over the owner — a failed realloc
                 * orphaned the old block (the silent leak) and NULL'd
                 * the write below. Refuse: s->failed makes inflate_zlib
                 * free the STILL-VALID s->out and return NULL. */
                size_t ncap = s->outN + 4096;
                uint8_t *t = (uint8_t *)realloc(s->out, ncap);
                if (!t) { s->failed = 1; return 0; }
                s->out = t; s->outN = ncap;
            }
            s->out[s->outPos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29) { s->failed = 1; return 0; }
            int len = LEN_BASE[sym];
            int extra = LEN_EXTRA[sym];
            if (extra) { int e = inf_bits(s, extra); if (e < 0) return 0; len += e; }
            int dsym = huff_decode(s, dc);
            if (dsym < 0) return 0;
            if (dsym >= 30) { s->failed = 1; return 0; }
            int dist = DIST_BASE[dsym];
            int dextra = DIST_EXTRA[dsym];
            if (dextra) { int e = inf_bits(s, dextra); if (e < 0) return 0; dist += e; }
            if ((size_t)dist > s->outPos) { s->failed = 1; return 0; }
            if (s->outPos + (size_t)len > s->outN) {
                /* W198 (the W176 OOM law): same temp-pointer grow as the
                 * literal path above — the old block survives a refused
                 * grow, the size commits only on success (the growth
                 * arithmetic is unchanged: +4096 until the match fits) */
                size_t ncap = s->outN;
                while (s->outPos + (size_t)len > ncap) ncap += 4096;
                uint8_t *t = (uint8_t *)realloc(s->out, ncap);
                if (!t) { s->failed = 1; return 0; }
                s->out = t; s->outN = ncap;
            }
            /* W111 (perf): dist >= len -> the copy ranges provably never
             * overlap, so memcpy is byte-identical to the loop; the
             * overlapping LZ77 case (dist < len) keeps the verbatim
             * byte-by-byte replication semantics. */
            if ((size_t)dist >= (size_t)len) {
                memcpy(s->out + s->outPos, s->out + s->outPos - (size_t)dist,
                       (size_t)len);
                s->outPos += (size_t)len;
            } else {
                for (int i = 0; i < len; i++) {
                    s->out[s->outPos] = s->out[s->outPos - (size_t)dist];
                    s->outPos++;
                }
            }
        }
    }
}

static int inflate_fixed(InflateState *s) {
    short lengths[288];
    for (int i = 0; i < 144; i++) lengths[i] = 8;
    for (int i = 144; i < 256; i++) lengths[i] = 9;
    for (int i = 256; i < 280; i++) lengths[i] = 7;
    for (int i = 280; i < 288; i++) lengths[i] = 8;
    Huff lc; huff_build(&lc, lengths, 288);
    short dlengths[30];
    for (int i = 0; i < 30; i++) dlengths[i] = 5;
    Huff dc; huff_build(&dc, dlengths, 30);
    return inflate_codes(s, &lc, &dc);
}

static int inflate_dynamic(InflateState *s) {
    static const short ORDER[19] =
        {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    int nlit = inf_bits(s, 5);  if (nlit < 0) return 0;
    int ndist = inf_bits(s, 5); if (ndist < 0) return 0;
    int ncode = inf_bits(s, 4); if (ncode < 0) return 0;
    nlit += 257; ndist += 1; ncode += 4;
    if (nlit > 286 || ndist > 30) { s->failed = 1; return 0; }
    short lengths[320];
    memset(lengths, 0, sizeof(lengths));
    for (int i = 0; i < ncode; i++) {
        int b = inf_bits(s, 3); if (b < 0) return 0;
        lengths[ORDER[i]] = (short)b;
    }
    /* build the code-length Huffman tree */
    Huff cl;
    /* zlib: "invalid code lengths set" -- the CL tree must be complete */
    if (huff_build(&cl, lengths, 19) != 0) { s->failed = 1; return 0; }
    int n = 0;
    while (n < nlit + ndist) {
        int sym = huff_decode(s, &cl);
        if (sym < 0) return 0;
        if (sym < 16) {
            lengths[n++] = (short)sym;
        } else if (sym == 16) {
            if (n == 0) { s->failed = 1; return 0; }
            int rep = inf_bits(s, 2); if (rep < 0) return 0;
            rep += 3;
            /* W170 (W154/#742 law, restored): a repeat that would run PAST
             * nlen+ndist is REJECTED, not truncated — puff.c:724-725
             * ("if (index + symbol > nlen + ndist) return -6; too many
             * lengths!") and zlib inflate.c TABLE ("invalid bit length
             * repeat"). The exact-fill boundary (==) stays legal. */
            if (n + rep > nlit + ndist) { s->failed = 1; return 0; }
            short prev = lengths[n - 1];
            while (rep--) lengths[n++] = prev;
        } else if (sym == 17) {
            int rep = inf_bits(s, 3); if (rep < 0) return 0;
            rep += 3;
            if (n + rep > nlit + ndist) { s->failed = 1; return 0; }
            while (rep--) lengths[n++] = 0;
        } else { /* 18 */
            int rep = inf_bits(s, 7); if (rep < 0) return 0;
            rep += 11;
            if (n + rep > nlit + ndist) { s->failed = 1; return 0; }
            while (rep--) lengths[n++] = 0;
        }
    }
    if (lengths[256] == 0) { s->failed = 1; return 0; }
    Huff lc;
    int err = huff_build(&lc, lengths, nlit);
    if (err && (err < 0 || nlit != lc.count[0] + lc.count[1]))
        { s->failed = 1; return 0; }  /* "invalid literal/lengths set" */
    Huff dc;
    err = huff_build(&dc, lengths + nlit, ndist);
    if (err && (err < 0 || ndist != dc.count[0] + dc.count[1]))
        { s->failed = 1; return 0; }  /* "invalid distances set" */
    return inflate_codes(s, &lc, &dc);
}

/* W198-I (integrity, the #936 loud-rejection law): the RFC checksums.
 * Neither the PNG chunk CRC32 (RFC 2083 §5.5) nor the zlib adler32
 * (RFC 1950 §2.2) was ever verified — a corrupt-but-inflatable rip
 * decoded "successfully" with silently wrong pixels, exactly the
 * failure the formats' checksums exist to catch. Both are checked now;
 * a mismatch is ONE clean rejection — this module's own NULL failure
 * contract (the callers' existing warn + w/h -1 + continue), never a
 * partial decode, never a silent best-effort. Self-contained per the
 * fragment's no-zlib law: the CRC table is the same 0xEDB88320
 * polynomial the PNG writer's crc32b uses (sh1_platform.c), in the
 * two-span running form of the W186-D fix (distinct name — the unity
 * build would collide with the writer's static); the adler32 is the
 * RFC 1950 §8.2 form with the standard 5552-byte deferred modulo. */
static uint32_t inf_crc32_run(uint32_t c, const uint8_t *p, size_t n) {
    static uint32_t tab[256]; static int init;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c0 = i;
            for (int k = 0; k < 8; k++)
                c0 = (c0 & 1) ? (0xEDB88320u ^ (c0 >> 1)) : (c0 >> 1);
            tab[i] = c0;
        }
        init = 1;
    }
    for (size_t i = 0; i < n; i++) c = tab[(c ^ p[i]) & 255] ^ (c >> 8);
    return c;
}
static uint32_t inf_adler32(const uint8_t *p, size_t n) {
    uint32_t a = 1, b = 0;
    size_t i = 0;
    while (i < n) {
        size_t k = n - i;
        if (k > 5552) k = 5552;   /* NMAX: a,b provably < 2^32 until here */
        for (size_t j = 0; j < k; j++) { a += p[i++]; b += a; }
        a %= 65521; b %= 65521;
    }
    return (b << 16) | a;
}

/* raw DEFLATE stream decode (zlib wrapper: 2-byte hdr + adler32 trailer) */
static uint8_t *inflate_zlib(const uint8_t *in, size_t inN, size_t *outN) {
    if (inN < 6) return NULL;
    /* zlib header: CMF/FLG — check CM=8, FCHECK (FDICT is REJECTED below:
     * a preset-dictionary stream cannot be decoded without the dictionary —
     * zlib itself errors; the rips never set it) */
    if ((in[0] & 0x0F) != 8 || ((in[0] << 8) | in[1]) % 31 != 0) return NULL;
    if (in[1] & 0x20) return NULL; /* FDICT unsupported (not produced by encoders) */
    InflateState s;
    memset(&s, 0, sizeof(s));
    s.in = in + 2; s.inN = inN - 2 - 4;  /* skip trailing adler32 */
    s.out = (uint8_t *)malloc(4096);
    /* W198 (the W176 OOM law): the initial output buffer — unchecked,
     * every later write derefs NULL (inflate_codes' literal/match
     * writes), or a stored-first stream MASKS the failure (the
     * stored-block grow's realloc(NULL,..) "recovers" and the decode
     * returns bogus success). Nothing is owned yet: clean refuse. */
    if (!s.out) return NULL;
    s.outN = 4096;
    int final = 0;
    while (!final) {
        final = inf_bits(&s, 1);
        if (final < 0) break;
        int type = inf_bits(&s, 2);
        if (type < 0) break;
        if (type == 0) {
            /* stored block: go to the byte boundary — discard ONLY the
             * partial byte (bitcnt & 7). W154: the W111 fast-peek refill
             * can leave WHOLE bytes in bitbuf (bitcnt 8..15 — puff's
             * walk-only decoder keeps bitcnt <= 7, so its plain zero-
             * discard was safe; this port's peek broke that invariant),
             * and the old wholesale zeroing DROPPED a whole byte already
             * consumed from `in`, misreading LEN/NLEN one byte late on a
             * LEGAL stream (a huffman block whose end-of-block code is
             * short enough to leave >= 11 buffered bits, e.g. a dynamic
             * block with a 1..5-bit EOB, followed by a stored block).
             * The zlib law is BYTEBITS: hold >>= bits & 7 — whole bytes
             * are never dropped. The LEN/NLEN reads below pull those
             * buffered bytes through inf_bits(16) (RFC 1951 3.2.4: both
             * are LSB-first 16-bit values == the little-endian byte
             * order the old direct read used); after the two reads
             * bitcnt == 0 exactly, so the stored copy reads in[inPos]
             * at the true byte boundary.                                   */
            int part = s.bitcnt & 7;
            s.bitbuf >>= part; s.bitcnt -= part;
            int len16  = inf_bits(&s, 16);
            int nlen16 = inf_bits(&s, 16);
            if (len16 < 0 || nlen16 < 0) break;   /* EOF: inf_bits set failed */
            unsigned len  = (unsigned)len16;
            unsigned nlen = (unsigned)nlen16;
            if (len != (~nlen & 0xFFFF)) { s.failed = 1; break; }
            if (s.inPos + len > s.inN) { s.failed = 1; break; }
            if (s.outPos + len > s.outN) {
                /* W198 (the W176 OOM law): the temp-pointer grow — the
                 * old form's failed realloc NULL'd s.out (SEGV at the
                 * memcpy below) or orphaned the old block when the next
                 * realloc(NULL,..) "recovered" (bogus success, a leak,
                 * and an UNINITIALIZED head returned as decoded bytes).
                 * One realloc per doubling, exactly the old sequence —
                 * the refused step keeps the last-valid s.out, and the
                 * break rides the block loop's own s.failed cleanup
                 * (free(s.out); return NULL). */
                while (s.outPos + len > s.outN) {
                    size_t ncap = s.outN * 2;
                    uint8_t *t = (uint8_t *)realloc(s.out, ncap);
                    if (!t) { s.failed = 1; break; }
                    s.out = t; s.outN = ncap;
                }
                if (s.failed) break;
            }
            memcpy(s.out + s.outPos, s.in + s.inPos, len);
            s.outPos += len; s.inPos += len;
        } else if (type == 1) {
            if (!inflate_fixed(&s)) { s.failed = 1; break; }
        } else if (type == 2) {
            if (!inflate_dynamic(&s)) { s.failed = 1; break; }
        } else {
            s.failed = 1; break;
        }
        if (s.failed) break;
    }
    if (s.failed) { free(s.out); return NULL; }
    /* W198-I: the adler32 trailer (RFC 1950 §2.2 — big-endian, over the
     * decompressed bytes). The trailer was excluded from the decode
     * input at the top; verify it now: a stream whose bytes do not
     * sum to its own checksum is corrupt and must not decode
     * "successfully" — one clean NULL. */
    {
        uint32_t want = ((uint32_t)in[inN - 4] << 24) |
                        ((uint32_t)in[inN - 3] << 16) |
                        ((uint32_t)in[inN - 2] << 8) |
                        (uint32_t)in[inN - 1];
        if (inf_adler32(s.out, s.outPos) != want) {
            free(s.out);
            return NULL;
        }
    }
    *outN = s.outPos;
    return s.out;
}

/* PNG decoder: 8-bit RGB/RGBA/palette/gray, non-interlaced (glTF rips).
 * Returns RGBA8 (w*h*4) or NULL.
 * W111 (perf): the probeOnly twin — png_probe_rgba — runs the IDENTICAL
 * validation pipeline (the chunk walk, the header/color-type checks, the
 * inflate, the rawN size check, and the per-row filter-byte legality
 * scan — the un-filter's own default-case failure, the ONLY post-inflate
 * failure the materializing decode can hit) but skips the un-filter,
 * the RGBA expansion and the blob bytes. It answers "would the full
 * decode succeed, and with which w/h" for callers that never
 * dereference the blob (the W103 rawTex-only materials — see the probe
 * call site in sh1_sh1x_ot.c) at a fraction of the cost, with the SAME
 * success/failure set as the materializing decode. */
static uint8_t *png_decode_impl(const uint8_t *d, size_t n, int *wOut, int *hOut,
                                 int probeOnly);
static uint8_t *png_decode_rgba(const uint8_t *d, size_t n, int *wOut, int *hOut) {
    return png_decode_impl(d, n, wOut, hOut, 0);
}
static int png_probe_rgba(const uint8_t *d, size_t n, int *wOut, int *hOut) {
    return png_decode_impl(d, n, wOut, hOut, 1) != NULL;
}
static uint8_t *png_decode_impl(const uint8_t *d, size_t n, int *wOut, int *hOut,
                                 int probeOnly) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (n < 8 || memcmp(d, sig, 8) != 0) return NULL;
    size_t p = 8;
    int w = 0, h = 0, depth = 0, ctype = 0, interlace = 0;
    uint8_t *idat = NULL; size_t idatN = 0, idatCap = 0;
    uint8_t palette[256 * 3]; int palN = 0;
    uint8_t trns[256]; int trnsN = 0;
    while (p + 8 <= n) {
        uint32_t len = ((uint32_t)d[p] << 24) | ((uint32_t)d[p+1] << 16) |
                       ((uint32_t)d[p+2] << 8) | d[p+3];
        const char *typ = (const char *)d + p + 4;
        const uint8_t *data = d + p + 8;
        /* v48 (PNG-1): a chunk whose declared length runs past the buffer
         * early-returns — but idat (the heap buffer accumulated from any
         * prior IDAT chunks) was NOT freed on this path (every other
         * failure path frees it); free it here like the rest. */
        if (p + 8 + (size_t)len + 4 > n) { free(idat); return NULL; }
        /* W198-I: the chunk CRC32 (RFC 2083 §5.5) — CRC over type||data,
         * big-endian trailing field (the bounds check above guarantees
         * it is readable). A chunk with a bad CRC "shall be considered
         * invalid": reject the whole decode — one clean failure, the
         * #936 loud-rejection law (never silently decode a corrupt rip).
         * Every chunk, ancillary included. */
        {
            uint32_t want = ((uint32_t)d[p + 8 + len] << 24) |
                            ((uint32_t)d[p + 9 + len] << 16) |
                            ((uint32_t)d[p + 10 + len] << 8) |
                            (uint32_t)d[p + 11 + len];
            uint32_t c = inf_crc32_run(0xFFFFFFFFu, (const uint8_t *)typ, 4);
            if (len) c = inf_crc32_run(c, data, len);
            if ((c ^ 0xFFFFFFFFu) != want) { free(idat); return NULL; }
        }
        if (!memcmp(typ, "IHDR", 4) && len >= 13) {
            w = (int)(((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
                      ((uint32_t)data[2] << 8) | data[3]);
            h = (int)(((uint32_t)data[4] << 24) | ((uint32_t)data[5] << 16) |
                      ((uint32_t)data[6] << 8) | data[7]);
            depth = data[8]; ctype = data[9];
            interlace = data[12];
        } else if (!memcmp(typ, "PLTE", 4)) {
            palN = (int)(len / 3);
            if (palN > 256) palN = 256;
            memcpy(palette, data, (size_t)palN * 3);
        } else if (!memcmp(typ, "tRNS", 4)) {
            trnsN = (int)(len < 256 ? len : 256);
            memcpy(trns, data, (size_t)trnsN);
        } else if (!memcmp(typ, "IDAT", 4)) {
            if (idatN + len > idatCap) {
                /* W198 (the W176 OOM law): the IDAT concat grow — a
                 * refused realloc must free the accumulated IDAT bytes
                 * (the old form memcpy'd through NULL at the concat
                 * below and lost the prior chunks' buffer) */
                size_t ncap = (idatN + len) * 2 + 1024;
                uint8_t *t = (uint8_t *)realloc(idat, ncap);
                if (!t) { free(idat); return NULL; }
                idat = t; idatCap = ncap;
            }
            memcpy(idat + idatN, data, len);
            idatN += len;
        } else if (!memcmp(typ, "IEND", 4)) {
            break;
        }
        p += 8 + len + 4;
    }
    if (!idat || w <= 0 || h <= 0 || interlace != 0 || depth != 8) { free(idat); return NULL; }
    int channels = ctype == 6 ? 4 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 0 ? 1 : ctype == 4 ? 2 : -1;
    if (channels < 0) { free(idat); return NULL; }
    /* v48 (PNG-2): color-type-3 (palette) without a usable PLTE — palN 0
     * (chunk missing, or shorter than one RGB entry) — used to decode
     * "successfully" with palette[idx*3..] read UNINITIALIZED (the
     * idx >= palN clamp routes every index to palette[0..2], stack
     * garbage painted as the texture). A paletted image without a
     * palette is spec-invalid; fail the decode like the other
     * invalid-PNG cases. (palN >= 1 keeps the clamp: palette[0..2] is
     * then initialized.) */
    if (ctype == 3 && palN == 0) { free(idat); return NULL; }

    size_t rawN = 0;
    uint8_t *raw = inflate_zlib(idat, idatN, &rawN);
    free(idat);
    if (!raw) return NULL;

    size_t stride = (size_t)w * (size_t)channels;
    if (rawN < (stride + 1) * (size_t)h) { free(raw); return NULL; }

    if (probeOnly) {
        /* the un-filter's failure set: only an illegal filter byte can
         * fail past this point (the RGBA expansion cannot fail) — the
         * scan replicates exactly which images the materializing decode
         * would reject */
        for (int y = 0; y < h; y++)
            if (raw[(size_t)y * (stride + 1)] > 4) { free(raw); return NULL; }
        free(raw);
        *wOut = w; *hOut = h;
        return (uint8_t *)1;              /* success sentinel — never freed */
    }

    /* un-filter */
    /* W111 (perf): the filter switch and the a/b/c lane tests are hoisted
     * OUT of the per-byte loop (the profile's #1 remaining self-time —
     * 0.38 s of a 0.63 s run: one switch + 2-3 ternaries per BYTE). The
     * per-byte ARITHMETIC is unchanged and evaluated in the same x order
     * (row-sequential reads of freshly written dst[] kept), so the
     * unfiltered bytes are bit-identical:
     *   - Sub (1):   x < ch -> a = 0 (plain copy); else v + dst[x-ch].
     *   - Up (2):    no prev row -> b = 0 (memcpy); else v + prev[x].
     *   - Average(3):x < ch -> a = 0 -> (b) >> 1; else (a + b) >> 1;
     *                no prev -> b = 0 too.
     *   - Paeth (4): the verbatim general predictor for x >= ch with a
     *                prev row. For the x < ch head (a = c = 0): p = b,
     *                pa = b, pb = 0, pc = b -> pa<=pb only at b = 0 (then
     *                a = 0 = b) else pb<=pc picks b — predictor = b for
     *                EVERY b, with a prev row; without one (b = c = 0)
     *                the head is a plain copy. For x >= ch without prev
     *                (b = c = 0): p = a, pa = 0 <= pb = pc = a ->
     *                predictor = a.                                              */
    uint8_t *lines = (uint8_t *)malloc(stride * (size_t)h);
    /* W198 (the W176 OOM law): the un-filter's writes would deref NULL
     * (the filter-0 memcpy / the per-row filter loops); raw is still
     * owned here */
    if (!lines) { free(raw); return NULL; }
    for (int y = 0; y < h; y++) {
        const uint8_t *src = raw + (size_t)y * (stride + 1);
        uint8_t filter = src[0];
        const uint8_t *cur = src + 1;
        uint8_t *dst = lines + (size_t)y * stride;
        const uint8_t *prev = y > 0 ? lines + (size_t)(y - 1) * stride : NULL;
        const size_t ch = (size_t)channels;
        const size_t head = ch < stride ? ch : stride;
        switch (filter) {
        case 0:                    /* None: the row is already the output */
            memcpy(dst, cur, stride);
            break;
        case 1:                     /* Sub: a = dst[x-ch] (0 for x < ch) */
            for (size_t x = 0; x < head; x++) dst[x] = cur[x];
            for (size_t x = ch; x < stride; x++)
                dst[x] = (uint8_t)(cur[x] + dst[x - ch]);
            break;
        case 2:                     /* Up: b = prev[x] (0 with no prev row) */
            if (prev)
                for (size_t x = 0; x < stride; x++)
                    dst[x] = (uint8_t)(cur[x] + prev[x]);
            else
                memcpy(dst, cur, stride);
            break;
        case 3:                     /* Average: v + ((a + b) >> 1) */
            if (!prev) {
                for (size_t x = 0; x < head; x++) dst[x] = cur[x];
                for (size_t x = ch; x < stride; x++)
                    dst[x] = (uint8_t)(cur[x] + (dst[x - ch] >> 1));
            } else {
                for (size_t x = 0; x < head; x++)
                    dst[x] = (uint8_t)(cur[x] + (prev[x] >> 1));
                for (size_t x = ch; x < stride; x++)
                    dst[x] = (uint8_t)(cur[x] + ((dst[x - ch] + prev[x]) >> 1));
            }
            break;
        case 4:                     /* Paeth */
            if (!prev) {
                for (size_t x = 0; x < head; x++) dst[x] = cur[x];
                for (size_t x = ch; x < stride; x++) {
                    int a = dst[x - ch];
                    dst[x] = (uint8_t)(cur[x] + a);  /* predictor = a */
                }
            } else {
                for (size_t x = 0; x < head; x++)
                    dst[x] = (uint8_t)(cur[x] + prev[x]);  /* predictor = b */
                for (size_t x = ch; x < stride; x++) {
                    int a = dst[x - ch], b = prev[x], c = prev[x - ch];
                    int pp = a + b - c;
                    int pa = pp > a ? pp - a : a - pp;
                    int pb = pp > b ? pp - b : b - pp;
                    int pc = pp > c ? pp - c : c - pp;
                    dst[x] = (uint8_t)(cur[x] +
                        ((pa <= pb && pa <= pc) ? a : (pb <= pc) ? b : c));
                }
            }
            break;
        default: free(raw); free(lines); return NULL;
        }
    }
    free(raw);

    /* expand to RGBA8 */
    uint8_t *rgba = (uint8_t *)malloc((size_t)w * h * 4);
    /* W198 (the W176 OOM law): the expansion's writes would deref NULL
     * (the dst[] stores below); raw is already freed, lines is still
     * owned here */
    if (!rgba) { free(lines); return NULL; }
    for (int y = 0; y < h; y++) {
        const uint8_t *line = lines + (size_t)y * stride;
        uint8_t *dst = rgba + (size_t)y * w * 4;
        for (int x = 0; x < w; x++) {
            const uint8_t *px = line + (size_t)x * channels;
            uint8_t r = 0, g = 0, b = 0, a = 255;
            switch (ctype) {
            case 6: r = px[0]; g = px[1]; b = px[2]; a = px[3]; break;
            case 2: r = px[0]; g = px[1]; b = px[2]; break;
            case 0: r = g = b = px[0]; break;
            case 4: r = g = b = px[0]; a = px[1]; break;
            case 3: {
                int idx = px[0];
                if (idx >= palN) idx = 0;
                r = palette[idx * 3]; g = palette[idx * 3 + 1]; b = palette[idx * 3 + 2];
                a = idx < trnsN ? trns[idx] : 255;
                break;
            }
            }
            dst[x * 4 + 0] = r; dst[x * 4 + 1] = g; dst[x * 4 + 2] = b; dst[x * 4 + 3] = a;
        }
    }
    free(lines);
    *wOut = w; *hOut = h;
    return rgba;
}

