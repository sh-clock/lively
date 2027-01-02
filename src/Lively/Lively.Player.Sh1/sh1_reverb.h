#ifndef SH1_REVERB_H
#define SH1_REVERB_H
/*
 * W236 — the SPU reverb convolver, transcribed VERBATIM from swanstation
 * (libretro/swanstation, GPL-3.0), src/core/spu.c at HEAD b3ba834 (the C89
 * core rewrite, commit 01a6ed6 "core: SPU and audio stream in C89").
 * Every function carries its swanstation line cite. The law itself is
 * Mednafen's (spu.c:803 "Reverb: the algorithm is Mednafen's"); the old C++
 * form — the worklog's cite — is SPU::ProcessReverb at 01a6ed6~1
 * src/core/spu.cpp:1551-1633, cross-verified identical (helpers:
 * ReverbMemoryAddress :1462-1472, ReverbRead :1480, ReverbWrite :1490,
 * Reverb4422 :1502-1513, Reverb2244 :1515-1527, ReverbSat :1528,
 * ReverbNeg :1535, IIASM :1540; the mix caller :1690-1726).
 *
 * THE ENGINE'S REGISTER DATA (the W136-T3 law, already ported to
 * sh1_audio.c:3092-3296): the game's own _spu_rev_param[172] /
 * _spu_rev_startaddr[10] / sd_reverb_area_size[10] / g_Sd_ReverbDepths[36],
 * written by SD_InitStruct (sd_call.c:322-345) via SpuSetReverbModeParam
 * (the register write path verified in the decomp's libspu objects:
 * s_srmp.o :0x46c-0x478 loads _spu_rev_startaddr[mode] and calls
 * _spu_FsetRXX(reg 0xD1 -> 0x1F801DA2 mBASE); _spu_FsetRXX spu.o:0x90c
 * writes sh value at 0x1F801800 + reg*2; the depth writes at 0x184/0x186
 * s_srmp.o :0x3bc/:0x3ec = the 0x1F801D84/86 vLOUT/vROUT registers).
 *
 * THE UNITS LAW (derived, all 10 modes): startaddr[m]*8 + area_size[m]
 * = 0x80000 exactly — the start table is in 8-byte units (the RAW mBASE
 * register value), the size in bytes, the work area ends at the 512K SPU
 * RAM top. ROOM (mode 1): mBASE 0xFB28 -> base byte 0x7D940, size 0x26C0.
 * swanstation's write law: base_address = value << 2, current = base
 * (spu.c:1767-1771).
 *
 * THE ONE PORT INTERPRETATION (documented, everything else verbatim):
 * the port's mix bus is MONO (sh1_audio.c mix_frame_at / the dump WAV
 * header). The SPU reverb is stereo. The mono attach runs the full stereo
 * network with left_in = right_in = the mono reverb-on voice sum and adds
 * the plain L+R downmix to the bus — the same plain-sum downmix the mono
 * mix applies to every other source. (The stereo convolver itself is
 * verbatim; only the bus is mono.)
 */
#include <string.h>

/* spu.c:806: REVERB_ADDRESS_MASK = RAM_MASK / 2 (RAM_SIZE = 512K) */
#define SH1_REV_RAM_SIZE  0x80000u
#define SH1_REV_RAM_MASK  (SH1_REV_RAM_SIZE - 1u)
#define SH1_REV_ADDR_MASK (SH1_REV_RAM_MASK / 2u)

/* spu.c:99-100 */
#define SH1_REV_CLAMP16(v) ((v) > 0x7FFF ? 0x7FFF : ((v) < -0x8000 ? -0x8000 : (v)))
#define SH1_REV_APPLY_VOLUME(sample, volume) (((sample) * (int)(volume)) >> 15)

/* spu.c:144-171 — the 32 reverb registers (0x1F801DC0..0x1F801DFE, the
 * write law rev[(offset - 0x1C0) / 2] = value, spu.c:1672-1679) */
typedef union sh1_reverb_regs {
    unsigned short rev[32];
    struct {
        unsigned short FB_SRC_A;   /* 0x1DC0 dAPF1 */
        unsigned short FB_SRC_B;   /* 0x1DC2 dAPF2 */
        short IIR_ALPHA;           /* 0x1DC4 vIIR  */
        short ACC_COEF_A;          /* 0x1DC6 vCOMB1 */
        short ACC_COEF_B;          /* 0x1DC8 vCOMB2 */
        short ACC_COEF_C;          /* 0x1DCA vCOMB3 */
        short ACC_COEF_D;          /* 0x1DCC vCOMB4 */
        short IIR_COEF;            /* 0x1DCE vWALL */
        short FB_ALPHA;            /* 0x1DD0 vAPF1 */
        short FB_X;                /* 0x1DD2 vAPF2 */
        unsigned short IIR_DEST_A[2]; /* 0x1DD4 mSAME  L/R */
        unsigned short ACC_SRC_A[2];  /* 0x1DD8 mCOMB1 L/R */
        unsigned short ACC_SRC_B[2];  /* 0x1DDC mCOMB2 L/R */
        unsigned short IIR_SRC_A[2];  /* 0x1DE0 dSAME  L/R */
        unsigned short IIR_DEST_B[2]; /* 0x1DE4 mDIFF  L/R */
        unsigned short ACC_SRC_C[2];  /* 0x1DEC mCOMB3 L/R */
        unsigned short ACC_SRC_D[2];  /* 0x1DF0? — the union order below is
                                       * spu.c:159-169 verbatim */
        unsigned short IIR_SRC_B[2];  /* dDIFF  L/R */
        unsigned short MIX_DEST_A[2]; /* mCON   L/R */
        unsigned short MIX_DEST_B[2]; /* mECHO  L/R */
        short IN_COEF[2];             /* vIN    L/R */
    } r;
} Sh1ReverbRegs;

typedef struct {
    Sh1ReverbRegs regs;            /* spu.c:358 s_reverb */
    unsigned int base_address;     /* spu.c:336 (mBASE << 2) & 0x3FFFF */
    unsigned int current_address;  /* spu.c:337 */
    int resample_buffer_position;  /* spu.c:338 (0..0x3F) */
    short vLOUT, vROUT;            /* spu.c:355-356 (0x1F801D84/86) */
    int enabled;                   /* SPUCNT bit 7 (spu.c:38, :865) */
    short downsample_buffer[2][128]; /* spu.c:365 — each sample twice */
    short upsample_buffer[2][64];    /* spu.c:366 — each result twice */
    unsigned char ram[SH1_REV_RAM_SIZE]; /* spu.c:368 s_ram (the convolver
                                          * touches only the work area) */
} Sh1ReverbState;

/* spu.c:312-313 — s_reverb_resample_coefficients (the middle 0x4000 tap is
 * applied separately; zeros left out) */
static const int sh1_rev_taps[20] = {
    -1, 2, -10, 35, -103, 266, -616, 1332, -2960, 10246, 10246, -2960,
    1332, -616, 266, -103, 35, -10, 2, -1
};

/* spu.c:810-815 — reverb_memory_address: the same-region wrap quirk.
 * In bytes; the register offsets are in 8-byte units (address << 2 in
 * halfword-offset space) and stay inside the work area. */
static unsigned int sh1_rev_mem_addr(Sh1ReverbState *S, unsigned int address)
{
    unsigned int offset = S->current_address + (address & SH1_REV_ADDR_MASK);
    offset += S->base_address &
              (unsigned int)(((int)(offset << 13)) >> 31);
    return (offset & SH1_REV_ADDR_MASK) * 2u;
}

/* spu.c:817-822 — reverb_read (int16 little-endian from s_ram) */
static int sh1_rev_read(Sh1ReverbState *S, unsigned int address, int offset)
{
    const unsigned char *p =
        &S->ram[sh1_rev_mem_addr(S, (address << 2) + (unsigned int)offset)];
    return (int)(short)((unsigned short)p[0] |
                        ((unsigned short)p[1] << 8));
}

/* spu.c:824-828 — reverb_write */
static void sh1_rev_write(Sh1ReverbState *S, unsigned int address, int value)
{
    unsigned char *p = &S->ram[sh1_rev_mem_addr(S, address << 2)];
    p[0] = (unsigned char)(value & 0xFF);
    p[1] = (unsigned char)((value >> 8) & 0xFF);
}

/* spu.c:831-839 — reverb_downsample (44.1 kHz -> 22.05 kHz). src points at
 * downsample_buffer[lr][(position - 38) & 0x3F]; the doubled samples make
 * the 40-halfword window contiguous. */
static int sh1_rev_downsample(const short *src)
{
    int out = 0x4000 * src[19];
    int i;
    for (i = 0; i < 20; i++)
        out += sh1_rev_taps[i] * src[i * 2];
    out >>= 15;
    return SH1_REV_CLAMP16(out);
}

/* spu.c:842-850 — reverb_upsample (22.05 kHz -> 44.1 kHz) */
static int sh1_rev_upsample(const short *src)
{
    int out = 0;
    int i;
    for (i = 0; i < 20; i++)
        out += sh1_rev_taps[i] * src[i];
    out >>= 14;
    return SH1_REV_CLAMP16(out);
}

/* spu.c:852 — REVERB_NEG */
#define SH1_REV_NEG(sample) (((sample) == -32768) ? 0x7FFF : -(sample))

/* spu.c:854-859 — reverb_iiasm (IIASM) */
static int sh1_rev_iiasm(int alpha, int sample)
{
    if (alpha == -32768)
        return (sample == -32768) ? 0 : (sample * -65536);
    return sample * (32768 - alpha);
}

/* spu.c:862-908 — reverb_step: one 22.05 kHz step for the left or right
 * channel; returns the output. The IIR block (the input injection + the
 * IIR_DEST writes) and the MIX writes run only under the master enable;
 * the ACC/FB compute runs regardless (the reads never write). */
static int sh1_rev_step(Sh1ReverbState *S, unsigned int lr, int input)
{
    const Sh1ReverbRegs *regs = &S->regs;
    int acc, fb_a, fb_b, mda, mdb, value;

    if (S->enabled) {
        const int in = (input * regs->r.IN_COEF[lr]) >> 14;
        int input_a, input_b, iir_a, iir_b;

        value   = (((sh1_rev_read(S, regs->r.IIR_SRC_A[lr], 0) *
                     regs->r.IIR_COEF) >> 14) + in) >> 1;
        input_a = SH1_REV_CLAMP16(value);
        value   = (((sh1_rev_read(S, regs->r.IIR_SRC_B[lr ^ 1], 0) *
                     regs->r.IIR_COEF) >> 14) + in) >> 1;
        input_b = SH1_REV_CLAMP16(value);
        value   = (((input_a * regs->r.IIR_ALPHA) >> 14) +
                   (sh1_rev_iiasm(regs->r.IIR_ALPHA,
                     sh1_rev_read(S, regs->r.IIR_DEST_A[lr], -1)) >> 14)) >> 1;
        iir_a   = SH1_REV_CLAMP16(value);
        value   = (((input_b * regs->r.IIR_ALPHA) >> 14) +
                   (sh1_rev_iiasm(regs->r.IIR_ALPHA,
                     sh1_rev_read(S, regs->r.IIR_DEST_B[lr], -1)) >> 14)) >> 1;
        iir_b   = SH1_REV_CLAMP16(value);

        sh1_rev_write(S, regs->r.IIR_DEST_A[lr], iir_a);
        sh1_rev_write(S, regs->r.IIR_DEST_B[lr], iir_b);
    }

    acc = ((sh1_rev_read(S, regs->r.ACC_SRC_A[lr], 0) *
            regs->r.ACC_COEF_A) >> 14)
        + ((sh1_rev_read(S, regs->r.ACC_SRC_B[lr], 0) *
            regs->r.ACC_COEF_B) >> 14)
        + ((sh1_rev_read(S, regs->r.ACC_SRC_C[lr], 0) *
            regs->r.ACC_COEF_C) >> 14)
        + ((sh1_rev_read(S, regs->r.ACC_SRC_D[lr], 0) *
            regs->r.ACC_COEF_D) >> 14);

    fb_a  = sh1_rev_read(S, (unsigned int)regs->r.MIX_DEST_A[lr] -
                              regs->r.FB_SRC_A, 0);
    fb_b  = sh1_rev_read(S, (unsigned int)regs->r.MIX_DEST_B[lr] -
                              regs->r.FB_SRC_B, 0);
    value = (acc + ((fb_a * SH1_REV_NEG(regs->r.FB_ALPHA)) >> 14)) >> 1;
    mda   = SH1_REV_CLAMP16(value);
    value = fb_a + ((((mda * regs->r.FB_ALPHA) >> 14) +
                     ((fb_b * SH1_REV_NEG(regs->r.FB_X)) >> 14)) >> 1);
    mdb   = SH1_REV_CLAMP16(value);

    if (S->enabled) {
        sh1_rev_write(S, regs->r.MIX_DEST_A[lr], mda);
        sh1_rev_write(S, regs->r.MIX_DEST_B[lr], mdb);
    }

    value = fb_b + ((mdb * regs->r.FB_X) >> 15);
    return SH1_REV_CLAMP16(value);
}

/* spu.c:910-951 — process_reverb: one 44.1 kHz stereo frame. The 22.05 kHz
 * network runs on odd resample positions; even positions replay the cached
 * window at src[9]. The current address advances once per network step and
 * wraps 0 -> base. The output applies the depth volumes (vLOUT/vROUT). */
static void sh1_reverb_process(Sh1ReverbState *S, int left_in, int right_in,
                               int *left_out, int *right_out)
{
    const unsigned int position = (unsigned int)S->resample_buffer_position;
    const unsigned int half     = position >> 1;
    const unsigned int up_offset = (half - 19) & 0x1Fu;
    int out[2];

    S->downsample_buffer[0][position | 0x00] = (short)left_in;
    S->downsample_buffer[0][position | 0x40] = (short)left_in;
    S->downsample_buffer[1][position | 0x00] = (short)right_in;
    S->downsample_buffer[1][position | 0x40] = (short)right_in;

    if (position & 1u) {
        unsigned int lr;
        for (lr = 0; lr < 2; lr++) {
            const int input = sh1_rev_downsample(
                &S->downsample_buffer[lr][(position - 38) & 0x3F]);
            const short result = (short)sh1_rev_step(S, lr, input);

            S->upsample_buffer[lr][half | 0x20] = result;
            S->upsample_buffer[lr][half]        = result;
        }

        S->current_address = (S->current_address + 1) & 0x3FFFFu;
        if (S->current_address == 0)
            S->current_address = S->base_address;

        out[0] = sh1_rev_upsample(&S->upsample_buffer[0][up_offset]);
        out[1] = sh1_rev_upsample(&S->upsample_buffer[1][up_offset]);
    } else {
        out[0] = S->upsample_buffer[0][up_offset + 9];
        out[1] = S->upsample_buffer[1][up_offset + 9];
    }

    S->resample_buffer_position = (int)((position + 1) & 0x3F);

    *left_out  = SH1_REV_APPLY_VOLUME(out[0], S->vLOUT);
    *right_out = SH1_REV_APPLY_VOLUME(out[1], S->vROUT);
}

/* ==================================================================== */
/* The engine-side laws (the decomp, cited per sh1_audio.c:3092-3186).   */
/* ==================================================================== */

/* SD_InitStruct (sd_call.c:327-329) + SpuSetReverbModeParam: load the
 * mode's 32 registers (the game's own ROOM preset — the same bytes
 * spu_reverb_room_regs16 extracts from SH1_SPU_REV_PARAM block 1), write
 * mBASE = the RAW _spu_rev_startaddr[1] = 0xFB28 (s_srmp.o :0x46c-0x478),
 * and SpuClearReverbWorkArea(1) (sd_call.c:328) zeroes the work area.
 * swanstation's write law: base = value << 2, current = base
 * (spu.c:1767-1771). Only the work area bytes are ever touched, so the
 * full-RAM clear is the area clear. */
static void sh1_reverb_arm(Sh1ReverbState *S,
                           const unsigned short rev32[32],
                           unsigned int mbase_raw)
{
    int i;
    for (i = 0; i < 32; i++) S->regs.rev[i] = rev32[i];
    S->base_address = (mbase_raw << 2) & 0x3FFFFu;
    S->current_address = S->base_address;
    S->resample_buffer_position = 0;
    S->enabled = 1;               /* SdUtReverbOn (sd_call.c:329) */
    /* a fresh-process boot: swanstation's buffers are zero-initialized
     * statics (spu.c:365-366) — arm() models the once-per-process boot,
     * so every generation starts from the same zero state */
    memset(S->downsample_buffer, 0, sizeof(S->downsample_buffer));
    memset(S->upsample_buffer, 0, sizeof(S->upsample_buffer));
    memset(S->ram, 0, sizeof(S->ram));
}

/* SdUtSetReverbDepth (smf_snd.c:1129-1138): depth.left = (l << 0x10) >> 8
 * = l << 8 -> the vLOUT/vROUT registers (s_srmp.o :0x3bc/:0x3ec; swanstation
 * spu.c:1743-1744). Boot: SdUtSetReverbDepth(20, 20) (sd_call.c:334) ->
 * 0x1400. The per-room row g_Sd_ReverbDepths[task - 170] (sd_dat.c:31-37,
 * sd_call.c:1314-1321) sets it only when it differs — otherwise the depth
 * PERSISTS (gSDVolConfig.reverbDepth). Depth 0 -> vLOUT 0 -> the wet term
 * is exactly 0 (the OFF-path byte-identity is the law itself). */
static void sh1_reverb_set_depth(Sh1ReverbState *S, int depth)
{
    S->vLOUT = (short)((unsigned int)depth << 8);
    S->vROUT = (short)((unsigned int)depth << 8);
}

/* The raw volume registers (the fuzz path drives these directly). */
static void sh1_reverb_set_volumes(Sh1ReverbState *S, int vlout, int vrout)
{
    S->vLOUT = (short)vlout;
    S->vROUT = (short)vrout;
}

/* The port's MONO attach: the SPU's stereo reverb on the mono bus — run
 * the verbatim stereo network with left_in = right_in = the clamped mono
 * reverb-on voice sum (swanstation's input clamp, spu.cpp:1716-1717 /
 * spu.c:1185), then add the plain L+R downmix (the documented port
 * interpretation — see the header comment). */
static int sh1_reverb_tick_mono(Sh1ReverbState *S, int in)
{
    int lo, ro;
    if (in > 0x7FFF) in = 0x7FFF;
    else if (in < -0x8000) in = -0x8000;
    sh1_reverb_process(S, in, in, &lo, &ro);
    return lo + ro;
}

#endif /* SH1_REVERB_H */
