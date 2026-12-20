#!/usr/bin/env python3
# ============================================================================
# ilm2gltf.py — Silent Hill 1 character (.ILM + .TIM + .ANM) -> skinned GLB
# W94-F1 (the ripper half; engine/ANM playback is F2's, NOT this tool's).
#
# GROUND TRUTH (silent-hill-decomp, every field verbatim-cited below):
#   * ILM = the LM model format used for skeletal characters
#     (docs/file_formats/ilm.ksy: "ILM is the 3D model format used for
#     skeletal characters in Silent Hill. The base format is LM.  Mesh
#     names store bone indices in the first two chars and bone names in
#     the remaining chars. Bone meshes are stored untransformed and the
#     ANM format is necessary to render the model correctly.")
#   * The LM container: include/bodyprog/formats/lm.h (s_LmHeader,
#     s_Material), include/bodyprog/formats/model.h (s_ModelHeader,
#     s_MeshHeader, s_Primitive), pointer fixups in
#     src/bodyprog/gfx/bodyprog_80055028.c:722-760 (Lm_HeaderPtrsInit /
#     ModelHeader_FixOffsets — all pointers are file-relative offsets).
#   * The character load chain:
#     src/bodyprog/world/draw.c:1157 WorldGfx_CharaModelLoad (queue the
#     .ILM + .TIM), :1229 WorldGfx_CharaModelProcessLoad
#       - Lm_HeaderPtrsInit (offset fixup)
#       - Lm_MaterialFileIdxApply (bind the material by the TIM file
#         name stem, materials.c:79-100 -> Lm_MaterialFsImageApply:110-128)
#       - Lm_MaterialFlagsApply (materials.c:229-267: rebases every prim's
#         clut (bits0) and UVs onto the live VRAM placement via
#         Model_MaterialFlagsApply, materials.c:269-311)
#       - Skeleton_Init + func_8004506C (bone.c:82-111: one skeleton bone
#         node per LM model, in MODEL ARRAY order) + func_80045258
#         (bone.c:154-174: the draw order = lmHdr->modelOrder) +
#         func_800452EC (bone.c:176-204: bone.modelIdx = the BONE INDEX
#         parsed from the first two ASCII digits of the model name) +
#         func_800453E8 (visibility flags).
#   * The draw: bone.c:264-415 func_80045534 — each bone node is drawn
#     under boneCoords[bone.modelIdx] (the ANM-driven GsCOORDINATE2
#     array; :361), via func_80057090 (bodyprog_80056D8C.c:129-165 ->
#     the field_B_0 path func_8005A21C:1569 for every chara model — all
#     four fetched charas carry field_B bit0).
#   * THE SHARED GTE VERTEX SCRATCH (the key ILM-only mechanic):
#     func_8005A900 (bodyprog_80056D8C.c:1788-1821) copies each drawn
#     model's vertex array into the SHARED scratch at
#     [s_ModelHeader.vertexOffset .. +vertexCount) and transforms ONLY
#     that slice by the model's bone matrix; func_8005AC50 (:1896-2042)
#     then emits each primitive's corners by ABSOLUTE scratch slot
#     (prim->faceIdxs, :1930-1931).  A face index may point OUTSIDE the
#     drawn model's own slice — the corner then reuses the VIEW-SPACE
#     vertex a previously drawn model left in that slot (modelOrder =
#     the draw order, func_80045258).  This is the cross-bone seam
#     welding: the corner rides the WRITER's bone.
#   * The ANM side (skeleton source only — playback is F2's):
#     include/bodyprog/formats/anm.h (s_AnmHeader, s_AnmBindPose) and
#     src/bodyprog/chara/anim.c:31-69 Anim_BonesInit
#     (curBoneCoord->super = &boneCoords[bindPoses[i].parentBone];
#     static bones get translationInitial << scaleLog2 and identity
#     rotation) — the bind skeleton of the GLB.
#   * The chara VRAM layout: draw.c:975-1025 Chara_FsImageCalc
#     (tPage/u/v/clutX/clutY per model slot) + fs_queue.c:643-677
#     Fs_QueuePostLoadTim (the TIM pixel block lands at VRAM
#     x = u + ((tPage[1]&0xF)<<6), y = v + ((tPage[1]<<4)&0x100), the
#     CLUT block at (clutX, clutY)) + materials.c:130-160
#     Material_FsImageApply (field_14 = (u*4, v) page-texel UV base for
#     4bpp, field_10 = (clutY<<6)|(clutX>>4)).
#
# EMISSION CONTRACT (glTF skinning that reproduces the engine verbatim):
#   * One glTF node per ANM bone, hierarchy from bindPoses[].parentBone.
#     Rest-pose local TRS = the Anim_BonesInit bind (identity rotation;
#     translation = translationInitial << scaleLog2, or keyframe-0 slot-0
#     data minus rootYOffset for the animated-translation bones —
#     anim.c:124-146; bone 0 is the game-driven actor root and stays
#     identity — anim.c:110-111 never writes bone 0).
#   * Mesh vertices are emitted in the ASSEMBLED BIND-POSE character
#     frame, with skin.inverseBindMatrices = inverse(bind world matrix)
#     per joint.  For any pose P the glTF skinning formula gives
#     v(P) = World_P(j) * inv(World_bind(j)) * (World_bind(j) * v_local)
#          = World_P(j) * v_local — EXACTLY the engine: every corner
#     rides the world matrix of the bone of the model that WROTE its
#     scratch slot when its primitive was drawn.
#   * Triangulation/winding: the PS1 GT4 draws (v0,v1,v2)+(v1,v3,v2)
#     (func_8005AC50:1933 f3==0xFF -> POLY_GT3, else POLY_GT4); the
#     export reverses to glTF CCW as (f0,f2,f1)+(f2,v3,f1) with
#     v3:=f2 for f3==0xFF — the SAME pair pattern as ipd2gltf's
#     EMISSION CONTRACT so a consumer can reconstruct quads
#     (idx[k+3]==idx[k+1] && idx[k+5]==idx[k+2]).
#   * Units/axes: engine Q8 units, y-down -> glTF meters via the
#     project-wide map (x,-y,-z) * (1/256) (ipd2gltf SCALE).
#
# W118 THE NAMING LAW (the owner's directive, verbatim): "you must ensure
# the glbs outputted by the scripts are named correctly according to decomp
# (i.e DummyDoctor.glb is made up and should be named appropriately)".  A
# chara GLB is named by its source .ILM file basename — the room-GLB law
# (ER04FD.glb from ER04FD.IPD) applied to CHARA/.  CHARA_FILE_INFOS rows
# sharing a modelFileIdx (chara_file_infos.c: DummyNurse+DummyDoctor ->
# DUMMY.ILM, Cybil+EndingCybil -> SIBYL.ILM, Dahlia+EndingDahlia ->
# DARIA.ILM, Kaufmann+EndingKaufmann -> KAU.ILM, MonsterIncubator+Incubator
# -> MAR.ILM) emit ONE <ILM-stem>.glb with every sharer's content folded
# in (its own ANM set in animations[] + aliasAnms, its voicelines, its
# charaId row in charaIds); no made-up <CharaName>.glb exists.
#
# Usage:
#   python3 tools/ilm2gltf.py --ilm input/chara/AR.ILM --tim input/chara/AR.TIM \
#       --anm input/anim/AR.ANM --out glbs_chara/AR.glb --chara Alessa
#   python3 tools/ilm2gltf.py --all-chara input --outdir glbs_chara
# ============================================================================

import argparse
import re
import io
import json
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ipd2gltf import (SCALE, TimFile, GltfBuilder, u8, s8, u16, s16, u32)

# ---------------------------------------------------------------------------
# The verbatim CHARA_FILE_INFOS rows (src/bodyprog/sys/chara_file_infos.c
# CHARA_FILE_INFOS + include/bodyprog/sys/chara_file_infos.h s_CharaFileInfo
# field layout) for the charas this tool emits.  The full table is engine
# data; only the fetched set is embedded (a missing chara is an error, not
# a guess).
CHARA_FILE_INFOS = {
    "Harry":    {"animFile": "HB_BASE.ANM", "modelFile": "HERO.ILM", "textureFile": "HERO.TIM",
                 "field_6": "Q8(0.25)", "materialBlendMode": "BlendMode_Additive",
                 "field_8": None, "cameraAnchor": "CameraAnchor_Character",
                 "cameraOffsetY": "Q8(-0.7)",
                 "decompEnum": "Chara_Harry"},
    "Alessa":   {"animFile": "AR.ANM", "modelFile": "AR.ILM", "textureFile": "AR.TIM",
                 "field_6": "Q8(0.25)", "materialBlendMode": "BlendMode_Additive",
                 "field_8": None, "cameraAnchor": "CameraAnchor_Character",
                 "cameraOffsetY": "Q8(-0.5)",
                 "decompEnum": "Chara_Alessa"},
    "Cheryl":   {"animFile": "SRL.ANM", "modelFile": "SRL.ILM", "textureFile": "SRL.TIM",
                 "field_6": "Q8(0.25)", "materialBlendMode": "BlendMode_Subtractive",
                 "field_8": None, "cameraAnchor": "CameraAnchor_Character",
                 "cameraOffsetY": "Q8(-0.5)",
                 "decompEnum": "Chara_Cheryl"},
    "Creeper":  {"animFile": "COC.ANM", "modelFile": "COC.ILM", "textureFile": "COC.TIM",
                 "field_6": "Q8(0.25)", "materialBlendMode": "BlendMode_Subtractive",
                 "field_8": None, "cameraAnchor": "CameraAnchor_Character",
                 "cameraOffsetY": "Q8(-0.5)",
                 "decompEnum": "Chara_Creeper"},
}

# ---------------------------------------------------------------------------
# THE FULL CHARA FILE INFOS ROSTER (W110-C) — parsed LIVE from the decomp
# (src/bodyprog/sys/chara_file_infos.c:6-53 CHARA_FILE_INFOS[] +
# include/bodyprog/sys/chara_file_infos.h:9-20 s_CharaFileInfo), the file
# ids resolved to the disc names through include/main/file_enum.USA.inc +
# include/main/file_table.USA.inc.  The row order == the e_CharaId order
# (include/bodyprog/chara/chara.h:69-125).  Every emitted GLB embeds the
# VERBATIM row (the field values exactly as the decomp table spells them).
# ---------------------------------------------------------------------------
DECOMP_ROOT = os.environ.get(
    "SH1_DECOMP",
    "/home/z/my-project/repos/silent-hill-decomp")


def load_chara_roster(decomp_root=DECOMP_ROOT):
    """The full CHARA_FILE_INFOS roster: {rowName: {animFile, modelFile,
    textureFile, field_6, materialBlendMode, field_8, cameraAnchor,
    cameraOffsetY, decompEnum, + the verbatim enum ids and disc paths}}.
    The parse's row order: [0] the comment-header artifact, [1] the
    Chara_None placeholder, [2..45] Harry..Padlock == e_CharaId 1..44
    (chara.h:69-125, chara_file_infos.c:9-52 — 44 chara rows; the None
    placeholder and the header/trailing artifacts are not charas)."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from gen_chara_voice_table import parse_chara_file_infos
    rows = parse_chara_file_infos(decomp_root)
    out = {}
    for r in rows:
        rowname = r["row"]
        # the honest row filter: Chara_None (the placeholder — its
        # modelFile is a TIM, not an ILM) and the parse's own comment
        # artifacts (the backticked header) are not chara rows
        if rowname == "None" or not rowname.isidentifier():
            continue
        enum = "Chara_" + rowname
        rec = {
            "animFile": r.get("animFileIdxName"),
            "modelFile": r.get("modelFileIdxName"),
            "textureFile": r.get("textureFileIdxName"),
            "animFileIdx": r.get("animFileIdx"),
            "modelFileIdx": r.get("modelFileIdx"),
            "textureFileIdx": r.get("textureFileIdx"),
            "animFileDisc": r.get("animFileIdxDisc"),
            "modelFileDisc": r.get("modelFileIdxDisc"),
            "textureFileDisc": r.get("textureFileIdxDisc"),
            "field_6": r.get("field_6"),
            "materialBlendMode": r.get("materialBlendMode"),
            "field_8": r.get("field_8"),
            "cameraAnchor": r.get("cameraAnchor"),
            "cameraOffsetY": r.get("cameraOffsetY"),
            "decompEnum": enum,
            "charaId": _CHARA_ID.get(enum),
            "srcRow": ("src/bodyprog/sys/chara_file_infos.c "
                       "CHARA_FILE_INFOS row " + r["row"]),
        }
        out[r["row"]] = rec
    return out


# e_CharaId (chara.h:69-125) — the row order is the id
_CHARA_ID = {
    "Chara_Harry": 1, "Chara_AirScreamer": 2, "Chara_NightFlutter": 3,
    "Chara_Groaner": 4, "Chara_Wormhead": 5, "Chara_LarvalStalker": 6,
    "Chara_Stalker": 7, "Chara_GreyChild": 8, "Chara_Mumbler": 9,
    "Chara_HangedScratcher": 10, "Chara_Creeper": 11, "Chara_Romper": 12,
    "Chara_Chicken": 13, "Chara_SplitHead": 14, "Chara_Floatstinger": 15,
    "Chara_PuppetNurse": 16, "Chara_DummyNurse": 17,
    "Chara_PuppetDoctor": 18, "Chara_DummyDoctor": 19,
    "Chara_Twinfeeler": 20, "Chara_Bloodsucker": 21, "Chara_Incubus": 22,
    "Chara_MonsterIncubator": 23, "Chara_MonsterCybil": 24,
    "Chara_LockerDeadBody": 25, "Chara_Cybil": 26, "Chara_EndingCybil": 27,
    "Chara_Cheryl": 28, "Chara_Cat": 29, "Chara_Dahlia": 30,
    "Chara_EndingDahlia": 31, "Chara_Lisa": 32, "Chara_BloodyLisa": 33,
    "Chara_Alessa": 34, "Chara_GhostChildAlessa": 35,
    "Chara_Incubator": 36, "Chara_BloodyIncubator": 37,
    "Chara_Kaufmann": 38, "Chara_EndingKaufmann": 39, "Chara_Flauros": 40,
    "Chara_LittleIncubus": 41, "Chara_GhostDoctor": 42,
    "Chara_Parasite": 43, "Chara_Padlock": 44,
}


def _roster_or_die(decomp_root=DECOMP_ROOT):
    """The roster, with the legacy hand-verified 4-chara dict merged in as
    a shape-compat fallback (the decomp parse is the source of truth; a
    missing decomp root is a hard error for --all-chara)."""
    try:
        return load_chara_roster(decomp_root)
    except (OSError, ValueError) as e:
        print(f"WARNING: the decomp roster parse failed ({e}) — falling "
              f"back to the fetched-4 dict", file=sys.stderr)
        return dict(CHARA_FILE_INFOS)


# ---------------------------------------------------------------------------
# THE CHARA VOICE TABLE (W110-B/C) — tools/chara_voice_table.json
# (gen_chara_voice_table.py output: the chara -> XA voiceline lines with
# the gSDXATable rows + the call-site citations).  The voice payload
# decode is tools/xa_adpcm.py (the SwanStation CD-XA decoder port).
# ---------------------------------------------------------------------------
VOICE_TABLE_PATH = os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "chara_voice_table.json")
XA_RIP_ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           "..", "input", "xa")

# W128-A1: THE VOICE XA ROOT LIST.  The voice table (W124-B4: 606 lines
# over 10 speakers) references EIGHT XA rip files — 05_02152, 10_04432,
# 15_07496, 20_06552, 25_03904, 30_04056, 35_26008, 40_10384 — but the
# tracked input/xa carries only FOUR (05/02152, 10_04432, 35_26008,
# 40_10384).  Every line whose xaFile was not staged decoded DATA-ONLY:
# 432 of 606 rows in the shipped corpus (KAU 0/63, ICU 0/22, LISA 16/136,
# SIBYL 46/198, DARIA 14/33, HERO 92/132) — the owner's "most voicelines
# are STILL missing" family (the console: "dialogue XA sfxId 4485: no
# payload staged — data-only").  THE LAW (the owner's, verbatim): "the
# ripper should be optimized to run in the default game rip directory" —
# the --all-chara ROOT is the rip root, and the rip's own XA/ dir is the
# PRIMARY source for the voice payload decode; the tracked input/xa stays
# the last-resort fallback (the drift audit proves it disc-identical).
# Order: <root>/XA, <root>/xa, then the tracked input/xa.


VOICE_XA_ROOTS = [XA_RIP_ROOT]


def set_voice_xa_roots(roots):
    """W128-A1: prepend the rip root's XA dirs (the --all-chara root)
    ahead of the tracked input/xa fallback.  Idempotent per root."""
    for r in roots:
        if r and r not in VOICE_XA_ROOTS:
            VOICE_XA_ROOTS.insert(0, r)


def load_voice_table():
    try:
        with open(VOICE_TABLE_PATH, "r", encoding="utf-8") as f:
            return json.load(f).get("charas", {})
    except (OSError, ValueError):
        return {}


def _b64(b):
    import base64
    return base64.b64encode(b).decode("ascii")


def decode_voice_line(line, xa_root=None):
    """One voice table line -> the embeddable payload dict: the lossless
    PCM16 stereo WAV (the SwanStation decode at the stream's native
    37800 Hz — cd_xa.cpp DecodeADPCMSector + cdrom.cpp:2298-2300 stereo
    count law) + the RAW XA payload bytes (the vagBytes twin law: the
    byte-exact 2304 B/sector sound-group payloads, re-decodable with the
    same law) + the timeline context + citations.  W128-A1: the search
    walks EVERY root in VOICE_XA_ROOTS (the rip's XA/ dir first — the
    owner's default-game-rip-directory law — then the tracked input/xa);
    a rip file found in ANY root embeds the full payload.  A file found
    in NO root emits the DATA-ONLY row (every tried root rides in the
    note; the corpus can be extended by staging the file)."""
    out = {
        "sfxId": line["sfxId"],
        "sfxEnum": line.get("sfxEnum"),
        "speaker": line.get("speaker"),
        "gSDXATableRow": line.get("gSDXATableRow"),
        "xaFile": line.get("xaFile"),
        "row": line.get("row"),
        "durationSec": line.get("durationSec"),
        "engineTicks": line.get("engineTicks"),
        "sites": line.get("sites"),
        "citations": line.get("citations"),
    }
    if line.get("pairedAlsoOn"):
        out["pairedAlsoOn"] = line["pairedAlsoOn"]
    roots = ([xa_root] if xa_root else []) + VOICE_XA_ROOTS
    rip_path = None
    tried = []
    for r in roots:
        p = os.path.join(r, line["xaFile"])
        tried.append(p)
        if os.path.isfile(p):
            rip_path = p
            break
    if rip_path is None:
        out["payload"] = None
        out["payloadNote"] = ("the XA rip %s is not staged in any root "
                              "(tried: %s) — data-only"
                              % (line["xaFile"], "; ".join(tried)))
        return out
    from xa_adpcm import XaRip
    rip = XaRip(rip_path)
    row = line["row"]
    pcm, frames, rate, payload, nsec, stereo = rip.decode_stream(
        row["field_8_24_file"], row["field_4_24_chan"],
        sector_start=row["sector"], audio_length=row["audioLength"])
    # W124-B4: the RAW-XA-ONLY form for the b4-corpus rows — the owner's
    # law ("as close to the original PS1 format as possible"): the payload
    # carries ONLY the byte-exact XA-ADPCM sound-group bytes (the 4:1
    # compressed disc form); the PLAYER decodes via the SwanStation cd_xa
    # law (sh1_audio.c's xa lazy decode).  The wav/wav44 duplication of
    # the full 595-line corpus would add ~1 GB of base64 to the GLBs; the
    # raw form is 228 MB total across the speaker GLBs.
    if line.get("source") == "b4-corpus":
        out.update({
            "payload": {
                "xaBytes": _b64(payload),
                "xaBytesSize": len(payload),
                "sectors": nsec,
                "form": "raw-xa-only",
                "decodeLaw": ("tools/xa_adpcm.py — SwanStation cd_xa.cpp:10-65 "
                              "DecodeXA_ADPCMChunk (filter tables :7-8, the "
                              "trunc-/64 predictor :55), DecodeADPCMSector "
                              ":83-106, the stream filter law cdrom.cpp:2260-"
                              "2283; the raw payload = the 18x128B sound groups "
                              "per sector (+24), re-decodable with the same law "
                              "— the PLAYER's lazy XA decode (sh1_audio.c) "
                              "consumes this form"),
                "xaBytesLaw": ("raw XA-ADPCM sound-group bytes, base64 — the "
                               "byte-exact game payload (the vagBytes twin "
                               "law); one sector = 2304 B = 2016 stereo frames "
                               "at 37800 Hz"),
            },
        })
        return out
    from xa_adpcm import wav_bytes, resample_44100
    wav = wav_bytes(pcm, rate, 2 if stereo else 1)
    # THE PLAYER FORM — SwanStation's own XA output stage (cdrom.cpp:2192-
    # 2237 ResampleXAADPCM: every 6 input frames -> 7 output at 44100 Hz
    # through the 32-entry ring + the 7 zigzag taps, cdrom.cpp:2160-2190).
    # This is the byte stream the CD drive hands the SPU serial input; the
    # PoC's cutscene player consumes EXACTLY this form (W111: the 44100
    # payload rides the SERIAL-INPUT law — summed per frame straight into
    # the mix, never an SPU voice's interpolator, spu.cpp:1699-1707).
    wav44 = wav_bytes(resample_44100(pcm, frames, stereo, rate == 18900),
                      44100, 2 if stereo else 1)
    out.update({
        "payload": {
            "wav": _b64(wav),
            "wav44": _b64(wav44),
            "wav44Rate": 44100,
            "wav44Law": ("CDROM::ResampleXAADPCM (cdrom.cpp:2192-2237) "
                          "+ ZigZagInterpolate (:2183-2190) + "
                          "s_zigzag_table (:2160-2181) — the 37800->44100 "
                          "(44100/37800 = 7/6) zigzag resample, the byte "
                          "stream the drive hands the SPU serial input; "
                          "the player consumes this form at pitch 0x1000"),
            "wavChannels": 2,
            "wavRate": rate,
            "wavFrames": frames,
            "wavDurationSec": round(frames / float(rate), 3),
            "xaBytes": _b64(payload),
            "xaBytesSize": len(payload),
            "sectors": nsec,
            "decodeLaw": ("tools/xa_adpcm.py — SwanStation cd_xa.cpp:10-65 "
                          "DecodeXA_ADPCMChunk (filter tables :7-8, the "
                          "trunc-/64 predictor :55), DecodeADPCMSector "
                          ":83-106, the stream filter law cdrom.cpp:2260-"
                          "2283; the raw payload = the 18x128B sound groups "
                          "per sector (+24), re-decodable with the same law"),
            "xaBytesLaw": ("raw XA-ADPCM sound-group bytes, base64 — the "
                           "byte-exact game payload (the vagBytes twin "
                           "law); one sector = 2304 B = 2016 stereo frames "
                           "at 37800 Hz"),
        },
        "rms": int(round((sum(x * x for x in pcm) / max(1, len(pcm))) ** 0.5)),
        "peak": max(max(pcm), -min(pcm)),
    })
    return out


def chara_voices_for(stem, table, chara_name=None):
    """The voice lines of one GLB stem, decoded — filtered to the lines
    THIS chara's own enum speaks (the shared-stem rows: Cybil and
    EndingCybil ride the SIBYL.ILM model; the table's SIBYL bucket holds
    BOTH charas' lines and each GLB carries its own — the speakerEnum
    filter).  The explicitly-paired lines (pairedAlsoOn — the BLISA/568
    transformation pair) ride regardless of the speaker.  W117: the
    song-length row (the UFO-ending credits XA, 173 s) ALSO embeds its
    full twin payloads — the owner's law "port over and play ALL
    voicelines, embed them in the EXTRAs field" (the 4658 row fires via
    the W117 map-event machine at its own case-17 time; the size cost
    ~30 MB on HERO.glb is accepted)."""
    rec = table.get(stem)
    if not rec:
        return []
    enum = ("Chara_" + chara_name) if chara_name else rec.get("enum")
    out = []
    for line in rec.get("lines", []):
        if (line.get("speakerEnum") != enum
                and not line.get("pairedAlsoOn")):
            continue          # the stem-sharing chara's own line set only
        out.append(decode_voice_line(line))
    return out


# The decomp bone-index enum with names (verbatim).  Only Harry's is fully
# defined in the decomp (include/maps/common/characters/harry.h:79-101,
# e_HarryBone); the other charas have no complete enum, so their bones are
# named from the ILM model names (the ilm.ksy contract: "bone names in the
# remaining chars" of the 8-char model name).
HARRY_BONE_NAMES = [
    "Root", "Torso", "Head", "LeftShoulder", "LeftUpperArm", "LeftForearm",
    "LeftHand", "RightShoulder", "RightUpperArm", "RightForearm",
    "RightHand", "Hips", "LeftThigh", "LeftShin", "LeftFoot",
    "RightThigh", "RightShin", "RightFoot",
]

# The Harry mesh-swap tables, VERBATIM (draw.c:1352-1414
# WorldGfx_HarryMeshSwap statics; the indices are LM model ARRAY indices —
# func_80045468 walks them through Bone_ModelIdxIterator, bone.c:29-58;
# BoneHierarchy_MultiModel = -3, BoneHierarchy_End = -2, bone.h:10-14).
HARRY_MESH_SWAP = {
    "variantBase": {"name": "D_800A9ECC", "arrayIdxs": [19, -3, 22, -2]},
    "variants": {
        "HarryVariantMesh_RightHandEmpty": {"name": "D_800A9ED0", "arrayIdxs": [19, -2]},
        "HarryVariantMesh_HandMelee": {"name": "D_800A9ED4", "arrayIdxs": [20, -2]},
        "HarryVariantMesh_RightHandGun": {"name": "D_800A9ED8", "arrayIdxs": [21, -2]},
        "HarryVariantMesh_RightHandRifle": {"name": "D_800A9EDC", "arrayIdxs": [22, -2]},
        "HarryVariantMesh_5": {"name": "D_800A9EE0", "arrayIdxs": [-2]},
    },
    "swappableBase": {"name": "D_800A9EE4", "arrayIdxs": [17, 18, -2]},
    "swappables": {
        "HarrySwappableMesh_RightHand": {"name": "D_800A9EE8", "arrayIdxs": [17, -2]},
        "HarrySwappableMesh_LeftHand": {"name": "D_800A9EEC", "arrayIdxs": [18, -2]},
    },
    "enumValues": {"HarrySwappableMesh_None": 0, "HarrySwappableMesh_RightHand": 1,
                   "HarrySwappableMesh_LeftHand": 2,
                   "HarryVariantMesh_None": 0, "HarryVariantMesh_RightHandEmpty": 1,
                   "HarryVariantMesh_HandMelee": 2, "HarryVariantMesh_RightHandGun": 3,
                   "HarryVariantMesh_RightHandRifle": 4, "HarryVariantMesh_5": 5},
    "src": "draw.c:1352-1414 (func_80045468 toggles ModelFlag_31 per model array idx)",
}

# func_800571D0 (bodyprog_80056D8C.c:167-190) — field_B_1 -> OT section base.
OT_BASE_OF_FLAG_B1 = {0: 2, 1: 0, 2: 4, 3: 33, 4: 66, 5: 99}


# ---------------------------------------------------------------------------
# ILM (LM container) parse — struct-for-struct per formats/lm.h + model.h
# ---------------------------------------------------------------------------
class IlmMaterial:
    """s_Material (lm.h:11-31), 24 bytes, file form (texture is a relative
    offset in-file; the engine resolves it at Lm_HeaderPtrsInit)."""

    def __init__(self, data, off):
        self.name = data[off:off + 8].rstrip(b"\x00").decode("ascii", "replace")
        self.tex_off = u32(data, off + 8)
        self.field_C = u8(data, off + 12)
        self.field_E = u8(data, off + 14)
        self.field_F = u8(data, off + 15)
        self.field_10 = u16(data, off + 16)
        self.field_12 = u16(data, off + 18)
        self.field_14 = u16(data, off + 20)
        self.field_16 = u16(data, off + 22)
        self.raw = bytes(data[off:off + 24])


class IlmPrimitive:
    """s_Primitive (model.h:22-45), 20 bytes.
    bits1 byte @7: materialIdx:7 | isTransparent:1 (model.h:33-35)."""

    def __init__(self, data, off):
        self.u0, self.v0 = u8(data, off), u8(data, off + 1)
        self.bits0 = u16(data, off + 2)        # clut id (cba)
        self.u1, self.v1 = u8(data, off + 4), u8(data, off + 5)
        self.field_6 = u8(data, off + 6)
        self.b7 = u8(data, off + 7)
        self.material_idx = self.b7 & 0x7F
        self.is_transparent = (self.b7 >> 7) & 1
        self.u2, self.v2 = u8(data, off + 8), u8(data, off + 9)
        self.u3, self.v3 = u8(data, off + 10), u8(data, off + 11)
        self.faces = [u8(data, off + 12 + k) for k in range(4)]
        self.normal_slots = [u8(data, off + 16 + k) for k in range(4)]
        self.raw = bytes(data[off:off + 20])


class IlmMesh:
    """s_MeshHeader (model.h:48-59), 24 bytes.  unkPtr_14 = the normal slot
    table (unkCount_3 entries of slot->A-group index, the IPD-proven
    layout: a corner references slot j = prim->field_10[k]; its vertex is
    B[j] and its normal the A-group whose cumulative slot range contains j
    — ipd2gltf.py 'PLM_DATA_HEADER' contract, measured on 1936/1936 IPD
    meshes)."""

    def __init__(self, data, off, base):
        self.primitive_count = u8(data, off)
        self.vertex_count = u8(data, off + 1)
        self.normal_count = u8(data, off + 2)
        self.unk_count_3 = u8(data, off + 3)
        self.primitives = u32(data, off + 4)
        self.vertices_xy = u32(data, off + 8)
        self.vertices_z = u32(data, off + 12)
        self.normals = u32(data, off + 16)
        self.unk_ptr_14 = u32(data, off + 20)
        self.raw = bytes(data[off:off + 24])
        # resolved arrays (offsets are lmHdr-relative — ModelHeader_FixOffsets,
        # bodyprog_80055028.c:746-760)
        self.verts = [(s16(data, base + self.vertices_xy + v * 4),
                       s16(data, base + self.vertices_xy + v * 4 + 2),
                       s16(data, base + self.vertices_z + v * 2))
                      for v in range(self.vertex_count)]
        self.prim_list = [IlmPrimitive(data, base + self.primitives + 20 * j)
                          for j in range(self.primitive_count)]
        self.normals_a = [(s8(data, base + self.normals + n * 4),
                           s8(data, base + self.normals + n * 4 + 1),
                           s8(data, base + self.normals + n * 4 + 2),
                           u8(data, base + self.normals + n * 4 + 3))
                          for n in range(self.normal_count)]
        self.slot_table = [u8(data, base + self.unk_ptr_14 + k)
                           for k in range(self.unk_count_3)]


class IlmModel:
    """s_ModelHeader (model.h:62-73), 16 bytes.  name[0:2] = the ASCII bone
    index (bone.c:189-199 func_800452EC: tens = name[0]-'0',
    ones = name[1]-'0'); name[2:] = the bone/mesh name (ilm.ksy)."""

    def __init__(self, data, off, base):
        raw_name = bytes(data[off:off + 8])
        self.name = raw_name.rstrip(b"\x00").decode("ascii", "replace")
        self.raw_name = raw_name
        digits = raw_name[:2]
        self.bone = (int(digits) if digits.isdigit() else None)
        self.mesh_count = u8(data, off + 8)
        self.vertex_offset = u8(data, off + 9)   # scratch base (func_8005A900)
        self.normal_offset = u8(data, off + 10)  # normal slot table base
        self.field_B = u8(data, off + 11)
        self.meshes_off = u32(data, off + 12)
        self.raw = bytes(data[off:off + 16])
        self.meshes = [IlmMesh(data, base + self.meshes_off + 24 * m, base)
                       for m in range(self.mesh_count)]

    @property
    def flag_b0(self):    # bit 0: the chara draw path func_8005A21C
        return self.field_B & 1

    @property
    def flag_b1(self):    # bits 1-3: OT section base selector
        return (self.field_B >> 1) & 7

    @property
    def flag_b4(self):    # bits 4-5: alternate draw path func_80059D50
        return (self.field_B >> 4) & 3

    @property
    def unk_b6(self):
        return (self.field_B >> 6) & 3

    @property
    def ot_base(self):    # func_800571D0, verbatim
        return OT_BASE_OF_FLAG_B1.get(self.flag_b1, 2)


class IlmFile:
    """s_LmHeader (lm.h:34-45), 20 bytes + the tables.  All offsets are
    relative to the header (PTR_OFFSET_RESOLVE, bodyprog_80055028.c:722-744)."""

    def __init__(self, data):
        self.data = data
        self.magic = u8(data, 0)              # LM_HEADER_MAGIC '0' (lm.h:7)
        self.version = u8(data, 1)            # LM_VERSION 6 (lm.h:8)
        self.is_loaded = u8(data, 2)          # runtime bool, 0 in files
        self.material_count = u8(data, 3)
        self.materials_off = u32(data, 4)
        self.model_count = u8(data, 8)
        self.pad_9 = bytes(data[9:12])
        self.model_hdrs_off = u32(data, 12)
        self.model_order_off = u32(data, 16)
        if self.magic != 0x30:
            raise ValueError(f"bad LM magic 0x{self.magic:02X} (want '0')")
        if self.version != 6:
            raise ValueError(f"bad LM version {self.version} (want 6)")
        if any(self.pad_9):
            raise ValueError("s_LmHeader modelCount padding bytes nonzero")
        self.materials = [IlmMaterial(data, self.materials_off + 24 * t)
                          for t in range(self.material_count)]
        self.models = [IlmModel(data, self.model_hdrs_off + 16 * i, 0)
                       for i in range(self.model_count)]
        self.model_order = [u8(data, self.model_order_off + i)
                            for i in range(self.model_count)]
        self.header_raw = bytes(data[0:20])


# ---------------------------------------------------------------------------
# ANM parse — skeleton source ONLY (the header + bind poses; the keyframe
# array is read at keyframe 0 for the animated root translation slot).
# s_AnmHeader / s_AnmBindPose verbatim (include/bodyprog/formats/anm.h:5-28).
# ---------------------------------------------------------------------------
class AnmFile:
    def __init__(self, data):
        self.data = data
        (self.data_offset, self.rotation_bone_count, self.translation_bone_count,
         self.keyframe_data_size, self.bone_count, self.__pad, self.active_bone_flags,
         self.file_size, self.keyframe_count, self.scale_log2,
         self.root_y_offset) = struct.unpack_from("<HBBHBBIIHBB", data, 0)
        self.bind_poses = []
        for i in range(self.bone_count):
            p, r, t = struct.unpack_from("<bbb", data, 0x14 + 6 * i)
            ti = struct.unpack_from("<3b", data, 0x14 + 6 * i + 3)
            self.bind_poses.append({"parent": p, "rotationDataIdx": r,
                                    "translationDataIdx": t, "translationInitial": list(ti)})
        k0 = self.data_offset
        self.kf0_translation = list(struct.unpack_from(
            f"<{self.translation_bone_count * 3}b", data, k0)) \
            if self.translation_bone_count else []
        # header self-checks (anm.h:4-23; the keyframeDataSize law is the
        # struct invariant).  The fileSize law: dataOffset + kfDataSize*
        # keyframeCount <= fileSize <= the sector-padded file length --
        # the ENGINE's own bound (sh1_anm.c's loader checks exactly the
        # data overrun, fileSize itself stays informational); the strict
        # W80 equality held for the fetched-4 corpus but NOT the full
        # roster (BLS.ANM 18888 vs 18887, BAR +2, BFLU +3, WRM +2...:
        # the rips' sector padding + the files' own 0..3 B tail slack).
        want = self.rotation_bone_count * 9 + self.translation_bone_count * 3
        if self.keyframe_data_size != want:
            raise ValueError(f"keyframeDataSize {self.keyframe_data_size} != {want}")
        need = self.data_offset + self.keyframe_data_size * self.keyframe_count
        if not (need <= self.file_size <= len(data)):
            raise ValueError(
                f"fileSize {self.file_size} outside [{need}, {len(data)}] "
                f"(the engine's own overrun bound, sh1_anm.c:158-166)")
        self.file_size_slack = self.file_size - need

    def bind_local_translation(self, bone_idx):
        """The bind translation of one bone, in RAW engine Q8 units
        (anim.c:124-146 verbatim):
          translationDataIdx >= 0 -> keyframe-0 slot data << scaleLog2
            (idx 0 additionally: t[1] -= rootYOffset, anim.c:142-145)
          translationDataIdx < 0  -> translationInitial << scaleLog2"""
        bp = self.bind_poses[bone_idx]
        if bp["translationDataIdx"] >= 0:
            k = bp["translationDataIdx"] * 3
            tv = [self.kf0_translation[k + i] << self.scale_log2 for i in range(3)]
            if bp["translationDataIdx"] == 0:
                tv[1] -= self.root_y_offset
            return tv
        return [bp["translationInitial"][i] << self.scale_log2 for i in range(3)]


    def keyframes_parsed(self, data):
        """The full keyframe table, parsed (W110-C: ALL the animations,
        the raw twin of anmRaw): per keyframe, the FLAT translation
        channels (int8 [x,y,z] each, the first translationBoneCount*3
        bytes) and the FLAT rotation channels (int8 3x3 rows each, the
        next rotationBoneCount*9 bytes) - the Anim_BonesUpdate walk
        (anim.c:120-161: frame0Data + traIdx*3 / rotIdx*9, the tra
        int8<<scaleLog2 law at anim.c:135-136 with idx0's rootYOffset
        at :142-145, the rot int8<<5 law at anim.c:160-161)."""
        out = []
        for kf in range(self.keyframe_count):
            off = self.data_offset + self.keyframe_data_size * kf
            tra = list(struct.unpack_from(
                "<%db" % (self.translation_bone_count * 3), data, off)) \
                if self.translation_bone_count else []
            rot = list(struct.unpack_from(
                "<%db" % (self.rotation_bone_count * 9), data,
                off + self.translation_bone_count * 3)) \
                if self.rotation_bone_count else []
            out.append({"kf": kf, "tra": tra, "rot": rot})
        return out


def parse_anm_keyframes(anm, data):
    """The parsed keyframe table's CHANNEL form + the format law (the
    companion of the flat per-keyframe rows list the extras' `keyframes`
    carries): the per-channel form (readable on the spot) + the per-bone
    bind pose channel map that indexes it."""
    kfs = anm.keyframes_parsed(data)
    tra_channels = [{
        "channel": c,
        "frames": [[kf["tra"][c * 3 + i] for i in range(3)]
                   for kf in kfs],
    } for c in range(anm.translation_bone_count)]
    rot_channels = [{
        "channel": c,
        "frames": [[kf["rot"][c * 9 + i] for i in range(9)]
                   for kf in kfs],
    } for c in range(anm.rotation_bone_count)]
    return {
        "count": anm.keyframe_count,
        "dataSize": anm.keyframe_data_size,
        "translations": tra_channels,
        "rotations": rot_channels,
        "bindPoseChannelMap": [{
            "bone": i,
            "parent": bp["parent"],
            "rotationDataIdx": bp["rotationDataIdx"],
            "translationDataIdx": bp["translationDataIdx"],
        } for i, bp in enumerate(anm.bind_poses)],
        "law": ("Anim_BonesUpdate (anim.c:71-179): frameData = anmHdr + "
                "dataOffset + kfDataSize*kf; translation channel c of "
                "bone b = traIdx[b]*3 (int8 <<scaleLog2, channel 0 "
                "additionally t[1] -= rootYOffset at anim.c:142-145); "
                "rotation channel r of bone b = rotIdx[b]*9 after the "
                "translation block (int8 <<5, row-major 3x3, "
                "anim.c:160-161); the interpolation = the alpha blend "
                "between two keyframes (the ranges the map anim-info "
                "tables index)"),
    }


# ---------------------------------------------------------------------------
# The chara VRAM placement (draw.c:975-1025 Chara_FsImageCalc, verbatim)
# ---------------------------------------------------------------------------
def chara_fs_image(model_idx):
    """(tPage, u, v, clutX, clutY) for a map chara-model slot.  draw.c:975-
    1025: slots 0/1 -> tPage 28, v = modelIdx<<7; slots 2/3 -> tPage 29,
    v = (modelIdx-2)<<7; clut (704 + modelIdx*16, 464)."""
    if model_idx in (0, 1):
        return 28, 0, model_idx << 7, 704 + model_idx * 16, 464
    if model_idx in (2, 3):
        return 29, 0, (model_idx - 2) << 7, 704 + model_idx * 16, 464
    raise ValueError(f"modelIdx {model_idx} out of range (0..3)")


# ---------------------------------------------------------------------------
# The draw simulation: resolve every primitive corner's WRITER (the shared
# GTE scratch model — func_8005A900 for vertices, func_8005AA08 for the
# normal/color scratch, both read back by func_8005AC50 by absolute slot).
# ---------------------------------------------------------------------------
def simulate_draw(ilm):
    """Yield (order_pos, model_idx, mesh_i, mesh, prim, writers, nwriters)
    per primitive, in the engine's draw order (modelOrder via func_80045258).

    writers[k] = (writer_model_idx, writer_mesh_idx, writer_local_vert_idx)
    for the VERTEX scratch slot prim.faces[k] resolves to (with the POLY_GT3
    0xFF marker's corner 3 resolving to slot f2 — v3:=f2, the ipd2gltf
    degenerate-pair emission contract), as of this draw.

    nwriters[k] = (writer_model_idx, writer_mesh_idx, writer_local_normal_idx)
    for the NORMAL/COLOR scratch slot prim.field_10[k] resolves to.
    func_8005AA08 (bodyprog_80056D8C.c:1825-1894) writes the gte_nct color
    of normal j of the drawn mesh to field_21C[normalOffset + j] (the
    strgb3_vec triple-store at points=&field_21C[arg1], points++ per 3 —
    s_GteScratchData2, bodyprog_80056D8C.h:54); func_8005AC50:1964-1969
    reads field_21C[prim->field_10[k]].  unkPtr_14/unkCount_3 (the PLM
    A/B-group slot table, ALL 89 fetched chara meshes carry unkCount_3==0)
    is NOT involved in this path.

    Both scratches persist across models within the draw — func_8005A900 /
    func_8005AA08 only ever write [vertexOffset..+vertexCount) /
    [normalOffset..+normalCount) of the mesh being drawn; func_8005AC50 reads
    ANY slot by absolute index.  The writes and the prim emissions interleave
    PER MESH (func_8005A21C:1618-1631: verts, then normals if a light mode is
    active, then prims), so a slot holds the LAST mesh drawn covering it."""
    vert_writer = {}
    nrm_writer = {}
    for order_pos, model_idx in enumerate(ilm.model_order):
        model = ilm.models[model_idx]
        vo, no = model.vertex_offset, model.normal_offset
        for mesh_i, mesh in enumerate(model.meshes):
            for k in range(mesh.vertex_count):
                vert_writer[vo + k] = (model_idx, mesh_i, k)
            for j in range(mesh.normal_count):
                nrm_writer[no + j] = (model_idx, mesh_i, j)
            for prim in mesh.prim_list:
                writers = []
                for k in range(4):
                    slot = prim.faces[k]
                    if slot == 0xFF:
                        if k == 3:
                            slot = prim.faces[2]   # v3 := f2 (the GT3 marker)
                        else:
                            writers.append(None)
                            continue
                    writers.append(vert_writer.get(slot))
                nwriters = []
                for k in range(4):
                    nslot = prim.normal_slots[k]
                    if nslot == 0xFF:
                        nwriters.append(None)
                        continue
                    nwriters.append(nrm_writer.get(nslot))
                yield (order_pos, model_idx, mesh_i, mesh, prim,
                       writers, nwriters)


# ---------------------------------------------------------------------------
# The bind pose (identity-rotation skeleton assembly, Anim_BonesInit)
# ---------------------------------------------------------------------------
def bind_world_translations(anm):
    """World offset (raw Q8, engine axes y-down) of every bone at the
    identity-rotation bind: the parent-chain sum of the bind local
    translations (the GsCOORDINATE2 super-chain, anim.c:46; all local
    rotations identity at bind so no rotation composition is involved).
    Bone 0 is the game-driven actor root and stays IDENTITY — Anim_BonesInit
    (anim.c:36, GsInitCoordinate2(NULL, boneCoords)) zeroes it and
    Anim_BonesUpdate (anim.c:105-106 'Skip root bone (index 0)') NEVER writes
    it: the slot-0 root-motion channel is applied to the ROOT CHILDREN
    (bones with translationDataIdx==0 — Torso/Hips for AR/HERO/SRL, Head+/
    Chest for COC), not to bone 0 itself."""
    out = [None] * anm.bone_count
    out[0] = np.zeros(3, dtype=np.float64)   # bone 0: identity
    # W110-C: the full roster's ANMs sit a parent at a HIGHER index than
    # its child (BIRD.ANM etc. — the fetched-4 corpus never hit it), so a
    # single in-order pass leaves out[p] None; resolve in dependency order
    # to a fixed point, with the cycle guard (a malformed parent chain is
    # a hard error, never a silent wrong bind).
    remaining = list(range(1, anm.bone_count))
    guard = anm.bone_count + 2
    while remaining:
        nxt = []
        progressed = False
        for i in remaining:
            t = np.array(anm.bind_local_translation(i), dtype=np.float64)
            p = anm.bind_poses[i]["parent"]
            if p < 0:
                out[i] = t
                progressed = True
            elif out[p] is not None:
                out[i] = out[p] + t
                progressed = True
            else:
                nxt.append(i)
        remaining = nxt
        guard -= 1
        if not progressed:
            raise ValueError(
                "ANM bind-pose parent chain unresolved/cyclic for %d bones"
                % len(remaining))
    return out


def engine_to_gltf(v):
    """Engine Q8 y-down -> glTF meters (the project-wide (x,-y,-z)*SCALE)."""
    return np.array([v[0], -v[1], -v[2]], dtype=np.float64) * SCALE


# ---------------------------------------------------------------------------
# The emitter
# ---------------------------------------------------------------------------
def emit_chara(ilm_path, tim_path, anm_path, out_path, chara_name,
               model_idx=0, roster=None, voice_table=None,
               decomp_root=DECOMP_ROOT, fold=None):
    """Emit one chara GLB.  W118 THE NAMING LAW: the GLB is named by its
    source .ILM basename (out_path is the CALLER's law — <STEM>.glb; the
    room-GLB law's chara twin).  `fold` = the ALIAS chara rows that share
    this .ILM in CHARA_FILE_INFOS (chara_file_infos.c): each entry
    {name, info, anm_path} folds its own content into this one GLB —
    its own ANM set (glTF animations[], namespaced "<ANM-STEM>_" + the
    extras.chara.aliasAnms raw payload), its own XA voicelines (the
    voices list, speakerEnum-filtered per alias), and its charaId row
    (extras.chara.charaIds).  anm_path is None when the alias's animFile
    IS the primary's (DUMMY.ANM/MAR.ANM class — no second payload) or
    when its ANM is not staged under the rip (a loud metadata-only fold)."""
    if roster is None:
        roster = _roster_or_die(decomp_root)
    if chara_name not in roster:
        raise ValueError(f"unknown chara {chara_name!r} "
                         f"(roster: {sorted(roster)})")
    info = roster[chara_name]
    fold = list(fold or [])
    for fent in fold:
        if fent["name"] not in roster:
            raise ValueError(f"unknown fold alias {fent['name']!r} "
                             f"(roster: {sorted(roster)})")
    ilm = IlmFile(open(ilm_path, "rb").read())
    anm_bytes = open(anm_path, "rb").read()
    anm = AnmFile(anm_bytes)
    tim = (TimFile(os.path.basename(tim_path), open(tim_path, "rb").read())
           if tim_path else None)
    report = {"chara": chara_name, "ilm": os.path.basename(ilm_path),
              "tim": (os.path.basename(tim_path) if tim_path else None),
              "anm": os.path.basename(anm_path)}

    # ---- the material binding (draw.c:1238 Lm_MaterialFileIdxApply with
    # CHARA_FILE_INFOS[charaId].textureFileIdx -> Fs_GetFileName stem, e.g.
    # "AR" from AR.TIM; materials.c:110-128 COMPARE_FILENAMES 8-char match).
    # W110-C: the NO_VALUE-texture rows (DummyNurse/DummyDoctor —
    # chara_file_infos.c:17-20, textureFileIdx == NO_VALUE): the engine
    # loads NO TIM (draw.c:1192-1195 skips the read) and the material-name
    # match NEVER fires (materials.c:110-128 — no loaded file name to
    # match), so the prims keep the ILM's baked fields; the DUMMY.ILM
    # carries ZERO materials, i.e. every prim is the materialless 0x7F
    # class the engine flat-shades (Model_MaterialFlagsApply:283-286 sets
    # bits1.field_6 = 32).  The honest emission: the untextured material
    # class (no texture in the glTF material, the player's own v31.2
    # untextured-material law renders it flat)."
    stem = os.path.basename(tim_path if tim_path else ilm_path).rsplit(".", 1)[0]
    mat = next((m for m in ilm.materials if m.name[:8] == stem[:8]), None) \
        if tim is not None else None
    if mat is None and tim is not None and len(ilm.materials) == 1:
        mat = ilm.materials[0]
        report["materialFallback"] = (
            f"ILM material name {mat.name!r} != TIM stem {stem!r} — the "
            f"engine's Lm_MaterialFsImageApply name match would FAIL "
            f"(prims untextured); bound by single-material fallback")
    if mat is None and (tim is not None or len(ilm.materials) != 0):
        raise ValueError(f"no material matches TIM stem {stem!r}")

    # ---- the VRAM placement (Chara_FsImageCalc + Material_FsImageApply)
    t_page, img_u, img_v, clut_x, clut_y = chara_fs_image(model_idx)
    page_x = img_u + ((t_page & 0xF) << 6)          # fs_queue.c:657
    page_y = img_v + ((t_page << 4) & 0x100)        # fs_queue.c:660
    coeff = {0: 4, 1: 2, 2: 1}[tim.bpp] if tim else 4  # Material_FsImageApply:135-148
    live_field_14 = (img_u * coeff, img_v)          # materials.c:150-151
    live_field_14_u16 = (live_field_14[1] << 8) | live_field_14[0]
    live_field_10 = (clut_y << 6) | ((clut_x >> 4) & 0x3F)  # materials.c:158-159
    tex_w, tex_h = (tim.width, tim.height) if tim else (256, 256)

    def remap_uv(uv_u16):
        """Model_MaterialFlagsApply:299-306, VERBATIM — the rebase is a single
        u16 add on the packed (u | v<<8) pair, NOT per-component u8 math
        (a low-byte under/overflow carries into v in the engine's form;
        identical for this corpus where field_16==0 and live u==0, but kept
        exact): *(u16*)&prim->uK = field_14 + (uv - field_16)."""
        if mat is None:
            return uv_u16      # the materialless class: no rebase (the
                                # engine never applies one — the prim keeps
                                # its ILM-baked coords; the UV is inert for
                                # the untextured emission)
        return (live_field_14_u16 + (uv_u16 - mat.field_16)) & 0xFFFF

    def cba_block(bits0):
        """The BLOCK-RELATIVE clut id: bits0' = field_10 + (bits0 - field_12)
        (materials.c:297) — the field_10 delta is the block origin
        (clutX, clutY), so the in-block id is bits0 - field_12."""
        if mat is None:
            return 0           # the materialless class: no clut at all
        return (bits0 - mat.field_12) & 0xFFFF

    # ---- the bind skeleton + sanity
    bind_w = bind_world_translations(anm)
    for m in ilm.models:
        if m.bone is None:
            raise ValueError(f"model {m.name!r} name[0:2] not digits "
                             f"(bone.c:189-199 expects ASCII digits)")
        if m.bone >= anm.bone_count:
            raise ValueError(f"model {m.name!r} bone {m.bone} >= ANM "
                             f"boneCount {anm.bone_count}")

    # ---- corner resolution (the scratch writer mechanism)
    resolved = []      # per pack: (order_pos, model_idx, mesh_i, mesh, prim,
                      #              writers, nwriters)
    unresolved = 0
    packs = 0
    for (order_pos, model_idx, mesh_i, mesh, prim, writers,
         nwriters) in simulate_draw(ilm):
        packs += 1
        for w in writers:
            if w is None:
                unresolved += 1
        resolved.append((order_pos, model_idx, mesh_i, mesh, prim, writers,
                         nwriters))
    report["packs"] = packs
    report["unresolvedCorners"] = unresolved   # includes the 0xFF markers;
    # the real check is below (a non-0xFF face with no writer)

    # ---- texture variants (palette row per pack, the ipd2gltf convention)
    from PIL import Image
    variants = {}
    def texture_for(prim):
        if mat is None:
            return None        # the materialless class: ONE untextured group
        cb = cba_block(prim.bits0)
        key = ((cb & 0x7FC0) >> 6, (cb & 0x3F) << 4, prim.is_transparent)
        if key not in variants:
            pal, _row = tim.palette(cb)
            variants[key] = tim.decode(pal, prim.is_transparent)
        return key
    # ---- build the skinned primitives, grouped by texture variant
    prim_groups = {}
    fallback_normals = 0
    used_corners = 0
    for (order_pos, model_idx, mesh_i, mesh, prim, writers,
         nwriters) in resolved:
        if mat is not None and prim.material_idx >= len(ilm.materials):
            raise ValueError(f"prim materialIdx {prim.material_idx} invalid")
        # the materialless class (mat is None — the NO_VALUE-texture rows):
        # EVERY prim is the 0x7F materialless form regardless of its
        # materialIdx byte; the engine flat-shades it (bits1.field_6=32)
        mat_i = prim.material_idx if (prim.material_idx != 0x7F
                                       and mat is not None) else 0
        # NO_VALUE (0x7F) = materialless -> engine sets bits1.field_6=32
        # (Model_MaterialFlagsApply:283-286); our corpus is single-material.
        varkey = texture_for(prim)
        uvs = []
        for (uu, vv) in ((prim.u0, prim.v0), (prim.u1, prim.v1),
                         (prim.u2, prim.v2), (prim.u3, prim.v3)):
            if mat is None:
                # the materialless UV: the ILM's own baked coords, kept raw
                # (inert for the untextured emission; present so the
                # player's POSITION+TEXCOORD_0 primitive gates hold)
                uvs.append((uu / 255.0, vv / 255.0))
                continue
            pu, pv = remap_uv(uu | (vv << 8)) & 0xFF, remap_uv(uu | (vv << 8)) >> 8
            uvs.append(((pu - img_u * coeff) / tex_w,
                        (pv - img_v) / tex_h))
        gk = (mat_i, varkey)
        grp = prim_groups.setdefault(gk, {"pos": [], "nrm": [], "uv": [],
                                          "joint": [], "idx": [], "cache": {}})
        f0, f1, f2, f3 = prim.faces
        # the pack's four corners: (position, joint) — the writer's vertex in
        # the WRITER's bone-local frame, bound to the WRITER's bone.  Corner
        # k's vertex = scratch slot prim.faces[k]; the 0xFF marker (a POLY_GT3
        # on hardware, func_8005AC50:1933) resolves its vertex to slot f2
        # (v3:=f2) for the degenerate pair emission (the ipd2gltf EMISSION
        # CONTRACT: the zero-area second triangle keeps the pack a
        # reconstructable quad).
        corners = []
        ok = True
        for k in range(4):
            w = writers[k]           # the resolved writer (0xFF -> v3:=f2)
            if w is None:
                ok = False
                corners.append(None)
                continue
            w_model, w_mesh, w_local = w
            wm = ilm.models[w_model]
            if w_local >= len(wm.meshes[w_mesh].verts):
                ok = False
                break
            v_raw = np.array(wm.meshes[w_mesh].verts[w_local],
                             dtype=np.float64)
            pos = engine_to_gltf(bind_w[wm.bone] + v_raw)
            corners.append((pos, wm.bone))
        if not ok:
            # a real unresolved face (no writer covered its slot — stale
            # VRAM on hardware): refuse rather than guess
            raise ValueError(
                f"model {ilm.models[model_idx].name!r} prim faces "
                f"{prim.faces}: a slot has no writer at draw time "
                f"(order pos {order_pos})")
        # the two GT4 triangles reversed to glTF CCW (the PS1 quad split is
        # (v0,v1,v2)+(v2,v1,v3), swanstation gpu_sw_backend.cpp:36-38 —
        # cyclically (v1,v3,v2), the same triangle); the 0xFF marker case
        # degenerates exactly like the hardware's second GT4 triangle
        for tri_k in (0, 1):
            tri = [(f0, 0, 0), (f2, 2, 2), (f1, 1, 1)] if tri_k == 0 else \
                  [(f2, 2, 2), (f3, 3, 3), (f1, 1, 1)]
            ids = []
            tri_ok = True
            for (slot, ui, ci) in tri:
                c = corners[ci]
                if c is None:
                    tri_ok = False
                    break
                pos, bone = c
                joint = bone      # node index == bone index (see below)
                # the normal: the shared normal/color scratch writer of slot
                # field_10[ci] (func_8005AA08 writes, func_8005AC50:1964-69
                # reads) — the WRITER mesh's engine-local direction, under
                # the WRITER's bone frame, mapped (x,-y,-z) and normalized
                nrm = None
                nw = nwriters[ci]
                if nw is not None:
                    wmn, wmesh, gidx = nw
                    a = ilm.models[wmn].meshes[wmesh].normals_a[gidx]
                    nrm = np.array([a[0], -a[1], -a[2]], dtype=np.float64)
                    nl = np.linalg.norm(nrm)
                    if nl < 1e-9:
                        nrm = None
                    else:
                        nrm /= nl
                if nrm is None:
                    nrm = "FLAT"    # resolved after the tri's positions
                ids.append((pos, uvs[ui], joint, nrm))
            if not tri_ok:
                continue
            # flat-normal fallback (the ipd2gltf documented convention):
            # FLAT is the string sentinel; real normals are np arrays
            is_flat = lambda d: isinstance(d, str) and d == "FLAT"
            if any(is_flat(e[3]) for e in ids):
                p = [e[0] for e in ids]
                fn = np.cross(p[1] - p[0], p[2] - p[0])
                nl = np.linalg.norm(fn)
                if nl < 1e-9:
                    continue
                fn = fn / nl
                ids = [(a, b, c, fn if is_flat(d) else d)
                       for (a, b, c, d) in ids]
                fallback_normals += 1
            for (pos, uv, joint, nrm) in ids:
                ck = (tuple(pos), tuple(nrm), uv, joint)
                if ck in grp["cache"]:
                    grp["idx"].append(grp["cache"][ck])
                else:
                    grp["pos"].append(pos)
                    grp["nrm"].append(nrm)
                    grp["uv"].append(uv)
                    grp["joint"].append(joint)
                    grp["cache"][ck] = len(grp["pos"]) - 1
                    grp["idx"].append(grp["cache"][ck])
                used_corners += 1
    report["fallbackNormals"] = fallback_normals

    # ---- the GLB
    b = GltfBuilder()
    b.json["asset"]["generator"] = ("ilm2gltf v1 (Silent Hill 1 ILM character "
                                    "converter, decomp-verified emission contract)")
    b.json["scenes"][0]["name"] = "chara"
    b.json["skins"] = []

    # joint nodes: node index == bone index (bone 0 = the game-driven actor
    # root, identity at rest — the ANM never writes bone 0, anim.c:110-111)
    bone_models = {}
    for i, model in enumerate(ilm.models):
        bone_models.setdefault(model.bone, []).append(i)
    node_of_bone = {}
    for bi in range(anm.bone_count):
        if chara_name == "Harry" and bi < len(HARRY_BONE_NAMES):
            nm = HARRY_BONE_NAMES[bi]
        else:
            mods = bone_models.get(bi, [])
            nm = (f"BONE{bi:02d}" if not mods
                  else ilm.models[mods[0]].name[2:].rstrip("_"))
        node = {"name": nm,
                "translation": ([0.0, 0.0, 0.0] if bi == 0 else
                                [float(x) for x in engine_to_gltf(
                                    np.array(anm.bind_local_translation(bi),
                                             dtype=np.float64))]),
                "extras": {"sh1xAnmBone": bi}}
        b.json["nodes"].append(node)
        node_of_bone[bi] = len(b.json["nodes"]) - 1
    for bi in range(anm.bone_count):
        p = anm.bind_poses[bi]["parent"]
        if bi > 0 and 0 <= p < anm.bone_count:
            b.json["nodes"][node_of_bone[p]].setdefault("children", []).append(
                node_of_bone[bi])
        else:
            b.json["scenes"][0]["nodes"].append(node_of_bone[bi])

    # primitives + materials
    from ipd2gltf import GltfBuilder as _G   # (already imported; keep style)
    prims = []
    for (gk, grp) in prim_groups.items():
        mat_i, varkey = gk
        if varkey is None:
            # the materialless 0x7F class: the UNTEXTURED material (the
            # engine's flat-shade law, Model_MaterialFlagsApply:283-286;
            # the player's v31.2 untextured-material law renders it flat)
            mat_idx = b.add_material(
                (mat_i, None), f"{stem}_materialless",
                tex_idx=None, alpha_mode="BLEND",
                extras={"sh1xMaterialIdx": mat_i,
                        "sh1xMaterialless": True,
                        "sh1xBlendMode": info["materialBlendMode"],
                        "sh1xMateriallessLaw": (
                            "CHARA_FILE_INFOS' textureFileIdx == NO_VALUE "
                            "(chara_file_infos.c) — the engine loads no TIM "
                            "(draw.c:1192-1195) and the material-name match "
                            "never fires (materials.c:110-128); the ILM "
                            "carries no materials so every prim is the "
                            "0x7F materialless class the engine flat-"
                            "shades (bits1.field_6=32, Model_"
                            "MaterialFlagsApply:283-286)")})
        else:
            pal_row, pal_x, stp = varkey
            img = variants[varkey]
            im = Image.fromarray(img)
            buf = io.BytesIO()
            im.save(buf, format="PNG")
            img_idx = b.add_image(buf.getvalue(),
                                  f"{stem}_pal{pal_row}_x{pal_x}_stp{stp}")
            tex_idx = b.add_texture(img_idx, nearest=True)  # the engine samples
                                                             # texel-1:1
            m = ilm.materials[mat_i]
            mat_idx = b.add_material(
                (mat_i, varkey), f"{stem}_{m.name}_pal{pal_row}_x{pal_x}",
                tex_idx=tex_idx, alpha_mode="BLEND",
                extras={"sh1xPalRow": pal_row, "sh1xPalX": pal_x, "sh1xStp": stp,
                        "sh1xMaterialIdx": mat_i,
                        "sh1xBlendMode": info["materialBlendMode"]})
        pos_acc = b.add_positions(grp["pos"])
        nrm_acc = b.add_normals(grp["nrm"])
        uv_acc = b.add_uvs(grp["uv"])
        # W97: glTF 2.0 spec compliance — JOINTS_0/WEIGHTS_0 MUST be VEC4
        # (spec 5.24.3: "JOINTS_0 ... vec4"; the old SCALAR emission forced
        # every spec-compliant consumer (three.js/Blender/glTF validators)
        # onto a garbage attribute path — the "noodle arms" class). Rigid
        # ILM skinning = 1 influence: (j,0,0,0)/(1,0,0,0), UBYTE joints
        # (max joint index 25 << 255 — COC's 26 bones hold the corpus
        # max; the old '17' was Harry's 18-bone maximum only).
        joint_arr = np.zeros((len(grp["pos"]), 4), dtype="<u1")
        joint_arr[:, 0] = np.asarray(grp["joint"], dtype="<u1")
        joint_acc = b._accessor(joint_arr, 5121, "VEC4", joint_arr.shape[0])
        weight_arr = np.zeros((len(grp["pos"]), 4), dtype="<f4")
        weight_arr[:, 0] = 1.0
        weight_acc = b._accessor(weight_arr, 5126, "VEC4", len(grp["pos"]))
        prims.append({
            "attributes": {"POSITION": pos_acc, "NORMAL": nrm_acc,
                           "TEXCOORD_0": uv_acc, "JOINTS_0": joint_acc,
                           "WEIGHTS_0": weight_acc},
            "indices": b.add_indices(grp["idx"]),
            "material": mat_idx, "mode": 4})
    if not prims:
        raise ValueError("no primitives emitted")
    mesh_idx = b.add_mesh(f"{stem}_skinned", prims)

    # inverse bind matrices = inverse(bind world) per joint.  At the bind all
    # local rotations are identity (Anim_BonesInit), so the bind world
    # matrix is a pure translation and the inverse is exact in float.
    # W97: the BYTES are COLUMN-MAJOR per the glTF 2.0 spec (accessor
    # matrices are column-major — spec 5.24.3 "data... in column-major
    # order"; numpy's C-order .tobytes() of a transposed matrix emits
    # m00 m10 m20 m30 | m01 ..., the translation at flat[12..14]). The
    # old row-major bytes put the translation at flat[3,7,11] — a
    # spec-compliant consumer read zeros there and produced the exact
    # "exploded mesh / noodle arms" symptom (the W97-A2 oracle measured
    # maxDev 2.482 m reading the old files per spec).
    ibm = []
    for bi in range(anm.bone_count):
        t = engine_to_gltf(bind_w[bi])
        m = np.eye(4)
        m[:3, 3] = -t
        ibm.append(m)
    # each 4x4 transposed, then C-order .tobytes() == the spec's
    # column-major element order (translation in the 4th column)
    ibm_arr = np.asarray(ibm, dtype="<f4").transpose(0, 2, 1).copy()
    ibm_acc = b._accessor(ibm_arr, 5126, "MAT4", ibm_arr.shape[0])
    joints = [node_of_bone[bi] for bi in range(anm.bone_count)]
    b.json["skins"].append({
        "name": f"{stem}_skin", "joints": joints,
        "inverseBindMatrices": ibm_acc, "skeleton": node_of_bone[0]})
    mesh_node = {"name": f"{stem}_mesh", "mesh": mesh_idx, "skin": 0}
    b.json["nodes"].append(mesh_node)
    # the mesh hangs under the actor root joint (bone 0): a skinning viewer
    # ignores its node transform (the joints drive it); a static viewer
    # renders the assembled bind pose in place.
    b.json["nodes"][node_of_bone[0]].setdefault("children", []).append(
        len(b.json["nodes"]) - 1)

    # ---- W110-C: the embedded ANM (raw + parsed) + the voice lines ----
    anm_raw_b64 = _b64(anm_bytes)
    keyframe_rows = anm.keyframes_parsed(anm_bytes)
    keyframe_channels = parse_anm_keyframes(anm, anm_bytes)
    if voice_table is None:
        voice_table = load_voice_table()
    voices = chara_voices_for(stem, voice_table, chara_name)

    # ---- W118: the FOLD — every shared-stem alias row's own content ----
    # The owner's directive (verbatim): "you must ensure the glbs outputted
    # by the scripts are named correctly according to decomp (i.e
    # DummyDoctor.glb is made up and should be named appropriately)".  The
    # LAW: a chara GLB is named by its source .ILM file basename — the
    # room-GLB law (ER04FD.glb from ER04FD.IPD) applied to CHARA.  The
    # decomp's CHARA_FILE_INFOS maps 44 e_CharaId rows onto (ANM, ILM,
    # TIM) triples in which SEVERAL rows share ONE modelFileIdx:
    #   chara_file_infos.c:25 DummyNurse  + :27 DummyDoctor  -> DUMMY.ILM
    #   chara_file_infos.c:34 Cybil       + :35 EndingCybil  -> SIBYL.ILM
    #   chara_file_infos.c:38 Dahlia      + :39 EndingDahlia -> DARIA.ILM
    #   chara_file_infos.c:46 Kaufmann    + :47 EndingKaufmann -> KAU.ILM
    #   chara_file_infos.c:31 MonsterIncubator + :44 Incubator -> MAR.ILM
    # (the SBL/SBL2, DA/DA2, KAU/KAU2 animFileIdx pairs are the rows' OWN
    # anims — map7_s03_3.c func_800E94F4 swaps EndingCybil's animFileIdx
    # between SBL/SBL2 at runtime).  ONE <ILM-stem>.glb per stem: the
    # primary (the e_CharaId-first row whose trio resolves) builds it; the
    # aliases FOLD their content into it — their ANM sets (glTF
    # animations[], the owner's law: ALL model-controlling animations in
    # the DEDICATED field) + their raw anm payload (extras aliasAnms) +
    # their XA voicelines (the voices list) + their charaId rows (the
    # charaIds metadata, so players still resolve spawns by e_CharaId).
    # NO made-up <CharaName>.glb is ever emitted.
    folds = []          # the parsed fold: alias ANMs + the alias voices
    alias_voices = {}
    for fent in fold:
        entry = dict(fent)
        entry["anm"] = entry["anm_bytes"] = entry["kfr"] = entry["kfc"] = None
        entry["anm_folded"] = False
        if fent.get("anm_path"):
            fb = open(fent["anm_path"], "rb").read()
            fa = AnmFile(fb)
            if fa.bone_count != anm.bone_count:
                raise ValueError(
                    f"fold alias {fent['name']!r} ANM "
                    f"{os.path.basename(fent['anm_path'])} boneCount "
                    f"{fa.bone_count} != the host {anm.bone_count} ("
                    f"{os.path.basename(ilm_path)} rides one skeleton — "
                    f"chara_file_infos.c's sharer rows share the ILM, a "
                    f"bone-count split means a WRONG fold)")
            entry["anm"] = fa
            entry["anm_bytes"] = fb
            entry["kfr"] = fa.keyframes_parsed(fb)
            entry["kfc"] = parse_anm_keyframes(fa, fb)
            entry["anm_folded"] = True
        folds.append(entry)
        alias_voices[fent["name"]] = chara_voices_for(
            stem, voice_table, fent["name"])
    voices += [v for fent in fold for v in alias_voices[fent["name"]]]

    # ---- SH1X extras (the universal container)
    extras = {
        "SH1X": {
            "format": "ILM-chara",
            "chara": {
                "name": chara_name,
                "charaFileInfo": info,
                "modelIdx": model_idx,
                "vram": {"tPage": t_page, "u": img_u, "v": img_v,
                         "pageX": page_x, "pageY": page_y,
                         "clutX": clut_x, "clutY": clut_y},
                "material": ({
                    "name": mat.name, "field_C": mat.field_C,
                    "field_E": mat.field_E, "field_F": mat.field_F,
                    "field_10": mat.field_10, "field_12": mat.field_12,
                    "field_14": mat.field_14, "field_16": mat.field_16,
                    "live_field_10": live_field_10,
                    "live_field_14": list(live_field_14)}
                    if mat is not None else {
                    "materialless": True,
                    "live_field_10": live_field_10,
                    "live_field_14": list(live_field_14),
                    "law": ("textureFileIdx == NO_VALUE — the engine loads "
                            "no TIM (draw.c:1192-1195) and the material "
                            "match never fires (materials.c:110-128); the "
                            "ILM carries no materials, every prim is the "
                            "0x7F materialless class (flat-shade, bits1."
                            "field_6=32, Model_MaterialFlagsApply:283-286)"
                    )}),
                "texture": ({"file": os.path.basename(tim_path),
                            "bpp": tim.bpp, "width": tex_w, "height": tex_h,
                            "clutW": tim.clut_w, "clutH": tim.clut_h}
                            if tim is not None else {
                            "file": None, "noValue": True,
                            "law": ("CHARA_FILE_INFOS' textureFileIdx == "
                                    "NO_VALUE (chara_file_infos.c) — no TIM "
                                    "exists on the disc for this chara")}),
                "ilm": {
                    "file": os.path.basename(ilm_path),
                    "headerRaw": ilm.header_raw.hex(),
                    "modelCount": ilm.model_count,
                    "materialCount": ilm.material_count,
                    "modelOrder": ilm.model_order,
                    "models": [{
                        "arrayIdx": i, "name": m.name, "bone": m.bone,
                        "vertexOffset": m.vertex_offset,
                        "normalOffset": m.normal_offset,
                        "field_B": m.field_B, "flagB0": m.flag_b0,
                        "flagB1": m.flag_b1, "flagB4": m.flag_b4,
                        "flagB6": m.unk_b6, "otBase": m.ot_base,
                        "meshCount": m.mesh_count,
                        "primCount": sum(mm.primitive_count for mm in m.meshes),
                        "vertexCount": sum(mm.vertex_count for mm in m.meshes),
                        "normalCount": sum(mm.normal_count for mm in m.meshes),
                        "slotTableCount": sum(mm.unk_count_3 for mm in m.meshes),
                        "headerRaw": m.raw.hex(),
                        "meshHeadersRaw": [mm.raw.hex() for mm in m.meshes],
                    } for i, m in enumerate(ilm.models)],
                    "materialsRaw": [m.raw.hex() for m in ilm.materials],
                },
                "anm": {
                    "file": os.path.basename(anm_path),
                    "dataOffset": anm.data_offset,
                    "rotationBoneCount": anm.rotation_bone_count,
                    "translationBoneCount": anm.translation_bone_count,
                    "keyframeDataSize": anm.keyframe_data_size,
                    "boneCount": anm.bone_count,
                    "activeBoneFlags": f"0x{anm.active_bone_flags:08X}",
                    "fileSize": anm.file_size,
                    "keyframeCount": anm.keyframe_count,
                    "scaleLog2": anm.scale_log2,
                    "rootYOffset": anm.root_y_offset,
                    "bindPoses": anm.bind_poses,
                    "kf0Translation": anm.kf0_translation,
                    "bindWorldTranslationQ8": [[float(x) for x in t]
                                               for t in bind_w],
                    # W110-C: the RAW ANM file bytes (base64) - the GLB
                    # alone carries every animation (the sh1_anm.c
                    # embedded-raw playback path reads exactly this)
                    "anmRaw": anm_raw_b64,
                    "anmRawSize": len(anm_bytes),
                    "anmRawLaw": ("the byte-exact ANIM/<animFile> file "
                                   "(CHARA_FILE_INFOS' animFileIdx - the "
                                   "engine's Fs_QueueStartReadAnm payload); "
                                   "the playback law: src/sh1_anm.c "
                                   "sh1_anm_load (Anim_BonesUpdate "
                                   "anim.c:71-179)"),
                    # W110-C: the PARSED keyframe table (all animations of
                    # the chara; the anim-info ranges index into it) — the
                    # per-keyframe rows, the readable-on-the-spot form
                    "keyframes": keyframe_rows,
                    # the per-channel twin + the Anim_BonesUpdate law
                    "keyframeChannels": keyframe_channels,
                },
                # W118 THE NAMING LAW's metadata: every e_CharaId row that
                # rides this ILM (the fold's charaId map — the players'
                # spawn resolver: Chara_Spawn casts e_CharaId, the GLB
                # answers by charaIds.rows[]).  Present ONLY on the folded
                # (shared-stem) GLBs; the 33 single-tenant stems carry one
                # row and stay exactly as before.
                **({"charaIds": {
                    "law": ("the W118 naming law: a chara GLB is named by "
                            "its source .ILM file basename (the room-GLB "
                            "law's chara twin); CHARA_FILE_INFOS rows "
                            "sharing a modelFileIdx emit ONE <ILM-stem>.glb "
                            "— the e_CharaId-first row is the primary (name/"
                            "charaFileInfo/anm), every later sharer an alias "
                            "row here whose own ANM rides aliasAnms and "
                            "whose voicelines ride the voices list"),
                    "rows": ([{
                        "name": chara_name, "charaId": info.get("charaId"),
                        "enum": info.get("decompEnum"),
                        "animFile": info.get("animFile"),
                        "modelFile": info.get("modelFile"),
                        "textureFile": info.get("textureFile"),
                        "srcRow": info.get("srcRow"), "primary": True,
                    }] + [{
                        "name": fent["name"],
                        "charaId": fent["info"].get("charaId"),
                        "enum": fent["info"].get("decompEnum"),
                        "animFile": fent["info"].get("animFile"),
                        "modelFile": fent["info"].get("modelFile"),
                        "textureFile": fent["info"].get("textureFile"),
                        "srcRow": fent["info"].get("srcRow"),
                        "primary": False,
                        "anmIn": ("aliasAnms" if entry["anm_folded"]
                                  else (None if fent.get("anm_missing")
                                        else "anm")),
                        **({"anmInNote": (
                                "the alias row's animFileIdx IS the "
                                "primary's ANM file (DUMMY.ANM for "
                                "DummyDoctor, chara_file_infos.c:27; "
                                "MAR.ANM for Incubator, :44) — the "
                                "primary's anm block is its payload "
                                "verbatim, no second copy")}
                           if (not entry["anm_folded"]
                               and not fent.get("anm_missing")) else {}),
                        **({"anmMissing": fent["anm_missing"],
                            "anmMissingLaw": (
                                "the alias row's own ANIM/<animFile> is not "
                                "staged under the rip — the charaId metadata "
                                "folds (the roster row is the decomp table "
                                "itself), the ANM payload does not (a loud "
                                "SKIP, never a silent loss)")}
                           if fent.get("anm_missing") else {}),
                    } for fent, entry in zip(fold, folds)]),
                }} if fold else {}),
                # W118: the folded alias ANMs — the same shape as the
                # primary "anm" block (the players' one reader, keyed by
                # chara/charaId/enum), one entry per alias row whose
                # animFileIdx is its OWN file (SBL2/DA2/KAU2; the DUMMY.ANM
                # /MAR.ANM sharers read the primary's anm block).  Absent
                # when no alias ANM folded (byte-stable DUMMY/MAR class).
                **({"aliasAnms": [{
                        "chara": fent["name"],
                        "charaId": fent["info"].get("charaId"),
                        "enum": fent["info"].get("decompEnum"),
                        "charaFileInfo": fent["info"],
                        "file": os.path.basename(entry["anm_path"]),
                        "dataOffset": entry["anm"].data_offset,
                        "rotationBoneCount": entry["anm"].rotation_bone_count,
                        "translationBoneCount": entry["anm"].translation_bone_count,
                        "keyframeDataSize": entry["anm"].keyframe_data_size,
                        "boneCount": entry["anm"].bone_count,
                        "activeBoneFlags":
                            f"0x{entry['anm'].active_bone_flags:08X}",
                        "fileSize": entry["anm"].file_size,
                        "keyframeCount": entry["anm"].keyframe_count,
                        "scaleLog2": entry["anm"].scale_log2,
                        "rootYOffset": entry["anm"].root_y_offset,
                        "bindPoses": entry["anm"].bind_poses,
                        "kf0Translation": entry["anm"].kf0_translation,
                        "bindWorldTranslationQ8": [
                            [float(x) for x in t]
                            for t in bind_world_translations(entry["anm"])],
                        "anmRaw": _b64(entry["anm_bytes"]),
                        "anmRawSize": len(entry["anm_bytes"]),
                        "anmRawLaw": ("the byte-exact ANIM/<animFile> of the "
                                       "FOLDED alias row (CHARA_FILE_INFOS' "
                                       "animFileIdx — e.g. EndingCybil's "
                                       "FILE_ANIM_SBL2_ANM, "
                                       "chara_file_infos.c:35); the "
                                       "engine's Fs_QueueStartReadAnm payload, "
                                       "folded into the ILM-stem GLB by the "
                                       "W118 naming law"),
                        "keyframes": entry["kfr"],
                        "keyframeChannels": entry["kfc"],
                    } for fent, entry in zip(fold, folds)
                      if entry["anm_folded"]]}
                   if any(e["anm_folded"] for e in folds) else {}),
                # W113: the GLB-ONLY law (the owner's directive) — the 38
                # live HB_M slots + the HBM6_S4B/S4C/HBM7_SLS specials +
                # the HB_WEP weapon files, RAW BYTES embedded in the chara
                # GLB (the engine's own Fs_QueueStartRead payload of
                # GameFs_PlayerMapAnimLoad, player_control.c:8290-8304 —
                # loaded per MAP by the player system at every boot/overlay
                # transition; the player reads them FIRST, the disk files
                # are the fallback). The per-map anim-info ROWS live in the
                # generated src/sh1_anm_map_infos.h (tools/gen_map_anim_
                # infos.py, the func_8007E8C0 copy law).
                **({"mapAnims": MAP_ANM_EMBED} if chara_name == "Harry" else {}),
                # W110-C: the chara's XA voicelines (the lossless PCM16
                # stereo WAV + the raw XA payload + the timeline context;
                # tools/chara_voice_table.json is the citation source)
                "voices": voices,
                "skin": {
                    "contract": ("JOINTS_0 = the bone of the LM model that "
                                 "wrote the corner's scratch slot at draw "
                                 "time (func_8005A900 + func_8005AC50, the "
                                 "modelOrder draw order); vertices are the "
                                 "assembled identity-rotation bind pose; "
                                 "inverseBindMatrices = inverse(bind world); "
                                 "WEIGHTS_0 = 1.0 (one bone per corner, the "
                                 "ILM rigid-piece skinning)"),
                    "boneToNode": {str(bi): node_of_bone[bi]
                                   for bi in range(anm.bone_count)},
                    "boneToModels": {str(bi): bone_models.get(bi, [])
                                     for bi in range(anm.bone_count)},
                },
                "emission": {
                    "packs": packs,
                    "fallbackNormals": fallback_normals,
                    "axisMap": "(x,-y,-z)*SCALE (engine y-down Q8 -> glTF m)",
                    "winding": ("PS1 GT4 (v0,v1,v2)+(v1,v3,v2) reversed to "
                                "glTF CCW (f0,f2,f1)+(f2,v3,f1); f3==0xFF "
                                "marks a triangle; the quad pair pattern "
                                "idx[k+3]==idx[k+1] && idx[k+5]==idx[k+2] "
                                "stays reconstructable"),
                },
            },
        }
    }

    # W113: the standard glTF animations[] — the owner's law (ALL the
    # chara's animations in the DEDICATED field). The raw anmRaw stays
    # the byte-exact PoC payload; these entries are the interop surface.
    std_anims = _emit_standard_animations(b, anm, keyframe_channels,
                                          node_of_bone,
                                          os.path.basename(anm_path))
    # W118: the FOLDED alias ANMs' standard animations[] — the owner's law
    # applied to the fold: the host GLB carries EVERY chara row's anim set
    # that rides its ILM (SIBYL.glb: the SBL set AND the SBL2 set; the
    # clip names carry the alias ANM's own disc stem as the namespace —
    # "SBL2_CybilAnim_Still_false" vs the primary's
    # "CybilAnim_Still_false").  The same node_of_bone (one skeleton per
    # ILM — the fold's bone-count gate above proved it).
    alias_anims = {}
    for fent, entry in zip(fold, folds):
        if not entry["anm_folded"]:
            continue
        anm_fn = os.path.basename(entry["anm_path"])
        prefix = anm_fn[:-4].upper() + "_"      # "SBL2_" — the disc stem
        alias_anims[fent["name"]] = _emit_standard_animations(
            b, entry["anm"], entry["kfc"], node_of_bone, anm_fn,
            name_prefix=prefix)
    if chara_name == "Harry":
        extras["SH1X"]["chara"]["meshSwap"] = HARRY_MESH_SWAP
        _load_map_anm_embed()
        # (the dict literal captures the module global at build time —
        # populate AFTER the load; the raw bytes + the enum law)
        if MAP_ANM_EMBED:
            extras["SH1X"]["chara"]["mapAnims"] = MAP_ANM_EMBED
        # W127: the map ANMs' PARSED keyframes ride the DEDICATED
        # animations[] field too (the owner's #1 law: ALL animations in
        # the glTF animations[] field, never EXTRAs-only — the W124
        # A5-F2 gap). ADDED to the raw payload above, never a
        # replacement (the payload stays the byte-exact
        # Fs_QueueStartRead form, the owner's PS1-native law).
        map_clips, map_clips_rowless = _emit_map_anm_animations(
            b, anm, anm_bytes, node_of_bone)
    else:
        map_clips, map_clips_rowless = {}, []
    b.json["scenes"][0]["extras"] = extras["SH1X"]
    total = b.write_glb(out_path)
    report["standardAnimations"] = std_anims
    report["aliasAnimations"] = alias_anims
    report["fold"] = [{"name": fent["name"],
                       "charaId": fent["info"].get("charaId"),
                       "animFile": fent["info"].get("animFile"),
                       "anmFolded": entry["anm_folded"],
                       "animations": alias_anims.get(fent["name"]),
                       "voiceLines": len(alias_voices.get(fent["name"], []))}
                      for fent, entry in zip(fold, folds)]
    report["mapAnimsEmbedded"] = (MAP_ANM_EMBED["count"]
                                  if MAP_ANM_EMBED else 0)
    report["mapAnimClips"] = map_clips
    report["mapAnimClipsTotal"] = sum(map_clips.values())
    report["mapAnimClipsRowless"] = map_clips_rowless

    n_pos = sum(len(g["pos"]) for g in prim_groups.values())
    n_idx = sum(len(g["idx"]) for g in prim_groups.values())
    report.update({"out": out_path, "bytes": total,
                   "models": ilm.model_count, "bones": anm.bone_count,
                   "primitives": len(prims), "vertices": n_pos,
                   "indices": n_idx, "variants": sorted(variants.keys()),
                   "anmRawSize": len(anm_bytes),
                   "keyframes": anm.keyframe_count,
                   "voices": voices,
                   "voiceLines": len(voices),
                   "voicePayloads": sum(1 for v in voices if v.get("payload"))})
    return report


# ---------------------------------------------------------------------------
# W113 — the standard glTF animations[] emission (the owner's law: ALL
# animations in the DEDICATED field, not EXTRAs) + the Harry map-ANM embed
# ---------------------------------------------------------------------------
CHARA_ANIM_INFOS = None
def _load_chara_anim_infos():
    """tools/chara_anim_infos.json — the per-ANM anim-info rows (the
    engine's own s_AnimInfo tables, transcribed from the decomp: the
    PoC's header census; rows carry {name, playback, rate, kfStart,
    kfEnd}). Rows with a kf RANGE are the emittable clips."""
    global CHARA_ANIM_INFOS
    import json as _j
    path = os.path.join(os.path.dirname(__file__), "chara_anim_infos.json")
    try:
        d = _j.load(open(path))
        CHARA_ANIM_INFOS = d.get("anims", {})
    except Exception as e:
        print(f"[ilm2gltf] WARN: chara_anim_infos.json unreadable ({e}); "
              "no standard animations[] emission")
        CHARA_ANIM_INFOS = {}

def _quat_from_conjugated(m9):
    """engine 3x3 Q12 (row-major, y-down) -> glTF quaternion (S M S,
    S = diag(1,-1,-1) — the same conjugation the node emission uses).
    The standard branch-first trace/axis construction."""
    import numpy as np
    m = np.array(m9, dtype=np.float64).reshape(3, 3) / 4096.0
    S = np.diag([1.0, -1.0, -1.0])
    m = S @ m @ S
    tr = m[0, 0] + m[1, 1] + m[2, 2]
    if tr > 0:
        s4 = np.sqrt(tr + 1.0) * 2.0
        q = np.array([(m[2, 1] - m[1, 2]) / s4,
                      (m[0, 2] - m[2, 0]) / s4,
                      (m[1, 0] - m[0, 1]) / s4,
                      0.5 * s4])
    else:
        i = int(np.argmax(np.diag(m)))
        j, k = (i + 1) % 3, (i + 2) % 3
        s4 = np.sqrt(max(1e-12, 1.0 + m[i, i] - m[j, j] - m[k, k])) * 2.0
        q = np.zeros(4)
        q[i] = 0.25 * s4
        q[3] = (m[k, j] - m[j, k]) / s4
        q[j] = (m[j, i] + m[i, j]) / s4
        q[k] = (m[k, i] + m[i, k]) / s4
    q = q / np.linalg.norm(q)
    return q  # [x, y, z, w]

def _emit_standard_animations(b, anm, keyframe_channels, node_of_bone,
                               anm_file, name_prefix=""):
    """Emit every anim-info row of the chara's ANM as a standard glTF
    animations[] entry: per-bone translation+rotation channels sampled at
    the row's keyframes, times = (kf - kfStart)/rate (the engine's own
    duration law: duration = keyframes/second, anim.c:17-29 + the PoC's
    sh1_anm.c:288-291). Rows without a kf range (pure blend/link rows)
    carry no samples of their own — they remain in extras.chara.anm. The
    raw bytes (anmRaw) stay the PoC's byte-exact payload; these entries
    are the interop surface for every glTF-conformant player.
    W118: name_prefix namespaces a FOLDED alias ANM's clips ("<STEM>_") so
    the host GLB's animations[] carries both sets without name collisions
    (SBL's and SBL2's rows share the row names — CybilAnim_Still/false
    rides both tables); the host-primary set keeps the unprefixed names.
    W118 anim-spec: the emitted animation is glTF 2.0 §5.23 CORRECT — the
    samplers ride the animation's OWN samplers[] array and channel.sampler
    is the INTEGER index into it. An inline-object channel.sampler makes
    three.js GLTFLoader reject the whole GLB ("Cannot read properties of
    undefined") — the owner's directive: "the glbs should be viewable
    through a standard gltf viewer without modification". Identical
    (input, output, interpolation) triples dedup to ONE sampler entry
    (the glb_rowanims_embed.py law's twin)."""
    _load_chara_anim_infos()
    entry = CHARA_ANIM_INFOS.get(anm_file) or {}
    def _rate(r):
        v = r.get("rate")
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            return float(v)
        try:
            return float(str(v).rstrip("f"))
        except Exception:
            return None
    rows = []
    for r in (entry.get("subAnims") or []):
        rt = _rate(r)
        if (r.get("kfStart") is not None and r.get("kfEnd") is not None
                and rt and rt > 0
                and isinstance(r.get("kfStart"), (int, float))
                and isinstance(r.get("kfEnd"), (int, float))
                and r["kfEnd"] >= r["kfStart"]):  # W115: a SINGLE-keyframe
            # row (kfEnd == kfStart) is a real engine hold-status row — a
            # 1-sample glTF clip (the static pose), legal in the format and
            # required by the owner's law that EVERY chara's animations[]
            # carries its rows (DUMMY.ANM is the 1-kf stub: its whole-file
            # clip [0..0] is exactly this class).  kfEnd < kfStart never
            # occurs in the decoded tables.
            r = dict(r); r["rate"] = rt
            rows.append(r)
    if not rows:
        return 0
    bmap = keyframe_channels["bindPoseChannelMap"]
    tra_ch = keyframe_channels["translations"]
    rot_ch = keyframe_channels["rotations"]
    sc = 1 << anm.scale_log2
    emitted = 0
    for row in rows:
        ks, ke, rate = row["kfStart"], row["kfEnd"], row["rate"]
        if ks < 0 or ke >= anm.keyframe_count:
            continue
        name = re.sub(r"[^A-Za-z0-9_.-]+", "_",
                      name_prefix + (row.get("name")
                                      or f"anim_{row.get('idx', emitted)}"))
        times = np.array([(kf - ks) / rate
                          for kf in range(ks, ke + 1)], dtype=np.float32)
        t_acc = b._accessor(times, 5126, "SCALAR", len(times),
                            name=f"{name}_t")
        # W118 anim-spec: the samplers[] array + INTEGER channel.sampler
        # (glTF 2.0 §5.23; the standard-viewer law — see the docstring).
        channels = []
        samplers = []
        smp_of = {}
        def _sampler(inp, out):
            key = (inp, out, "LINEAR")
            if key not in smp_of:
                smp_of[key] = len(samplers)
                samplers.append({"input": inp, "output": out,
                                 "interpolation": "LINEAR"})
            return smp_of[key]
        for bp in bmap:
            bn = bp["bone"]
            if bn <= 0 or bn not in node_of_bone:
                continue
            tgt = {"node": node_of_bone[bn]}
            ti, ri = bp["translationDataIdx"], bp["rotationDataIdx"]
            if ti is not None and ti >= 0 and ti < len(tra_ch):
                frames = tra_ch[ti]["frames"]
                outs = []
                for kf in range(ks, ke + 1):
                    tv = [frames[kf][i] << anm.scale_log2 for i in range(3)]
                    if ti == 0:
                        tv[1] -= anm.root_y_offset
                    v = engine_to_gltf(np.array(tv, dtype=np.float64))
                    outs.append([float(x) for x in v])
                arr = np.array(outs, dtype=np.float32)
                o_acc = b._accessor(arr, 5126, "VEC3", len(outs),
                                    name=f"{name}_b{bn}_t")
                channels.append({"sampler": _sampler(t_acc, o_acc),
                                 "target": {**tgt, "path": "translation"}})
            if ri is not None and ri >= 0 and ri < len(rot_ch):
                frames = rot_ch[ri]["frames"]
                outs = []
                for kf in range(ks, ke + 1):
                    m9 = [v << 5 for v in frames[kf]]
                    q = _quat_from_conjugated(m9)
                    outs.append([float(x) for x in q])
                arr = np.array(outs, dtype=np.float32)
                o_acc = b._accessor(arr, 5126, "VEC4", len(outs),
                                    name=f"{name}_b{bn}_r")
                channels.append({"sampler": _sampler(t_acc, o_acc),
                                 "target": {**tgt, "path": "rotation"}})
        if channels:
            b.json.setdefault("animations", []).append(
                {"name": name, "channels": channels, "samplers": samplers})
            emitted += 1
    return emitted

# the Harry map-ANM embed (the raw bytes of every staged map ANM file)
MAP_ANM_EMBED = None
def _load_map_anm_embed():
    """Every staged HB_M*/HBM*/HB_WEP*/HB_DUMMY map ANM found beside the
    rip inputs — the raw Fs_QueueStartRead payloads, base64. The player
    (sh1_anm_player_map_load_glb) reads them FIRST; the disk files become
    the fallback. Missing files are listed, not silently dropped."""
    global MAP_ANM_EMBED
    import base64, glob as _glob
    rows, missing = [], []
    stems = [f"HB_M{m}S{ss:02d}" for m in range(8)
             for ss in range(8)] + ["HB_MTS00", "HB_MXS00"] + [
        "HBM6_S4B", "HBM6_S4C", "HBM7_SLS", "HB_DUMMY"] + [
        f"HB_WEP{i}" for i in (1, 2, 3, 4, 6, 8, 9, 51, 52, 53, "AL")]
    for stem in stems:
        fn = stem + ".ANM"
        cands = [os.path.join(d, fn) for d in
                 ("input/anim", "input", os.path.dirname(__file__) + "/../input/anim")]
        src = next((c for c in cands if os.path.isfile(c)), None)
        if not src:
            missing.append(fn)
            continue
        data = open(src, "rb").read()
        rows.append({"file": fn,
                     "bytes": base64.b64encode(data).decode(),
                     "size": len(data)})
    law = ("GameFs_PlayerMapAnimLoad (player_control.c:8290-8304): "
           "Fs_QueueStartRead(FILE_ANIM_HB_M0S00_ANM + mapIdx, "
           "FS_BUFFER_4) — loaded per MAP at every boot/overlay "
           "transition; the 5 zero-byte slots ship no file "
           "(HB_M1S04/HB_M2S03/HB_M4S00/HB_M4S06/HB_M6S05); the specials "
           "HBM6_S4B/S4C/HBM7_SLS are the drivers' direct loads into the "
           "same FS_BUFFER_4 (map6_s04_2.c:1953/2157/3289, "
           "map7_s01_2.c:235); the per-map anim-info rows: "
           "src/sh1_anm_map_infos.h (tools/gen_map_anim_infos.py)")
    MAP_ANM_EMBED = {"law": law, "files": rows, "count": len(rows),
                     "notStaged": missing}


# ---------------------------------------------------------------------------
# W127 — THE MAP-ANM CLIPS INTO THE CHARA GLB'S OWN animations[] (the
# owner's #1 law, verbatim: "all animations / cutscenes should be stored
# within the glb itself ... there is literally a dedicated animations
# field in the glb format. ALL animations are to be stored there (not
# just default ones!)").  The W124 A5 audit's F2 gap: HERO.glb carried
# the map ANMs ONLY as the extras.chara.mapAnims RAW payload (the
# PS1-native form, KEPT); the parsed clips never reached the dedicated
# field.  This emission ADDS them — the raw payload stays byte-exact.
#
# THE CLIPS: every staged map ANM file's rows are its registry overlay's
# HARRY_M*_S*_ANIM_INFOS table (src/sh1_anm_map_infos.h, the generated
# registry — the file at e_MapIdx position i loads FILE enum 60+i; the
# three specials HBM6_S4B/S4C/HBM7_SLS bind their overlay's table, the
# drivers' direct FS_BUFFER_4 loads — gen_map_anim_infos.py's SPECIALS
# law).  Every kf-ranged row (rate > 0 — the W113 chara law: the
# kfStart-less blend rows and the rate-0 static rows carry no samples of
# their own) emits ONE animation:
#   name   = "<FILE-STEM>_st<status>_<once|loop|blend>" — the W118
#            <ANM-STEM>_ namespace law (the host GLB carries every ANM
#            set that rides its ILM without name collisions; the same
#            "<STEM>_" prefix the aliasAnms clips carry) on the W114-R3
#            rowname idiom (the status number IS the row's engine
#            identity — the per-map statuses have no decomp enum names,
#            harry.h:44-46);
#   chans  = the SAME Harry skeleton nodes the base clips target
#            (node_of_bone — HERO's own rig; the room GLBs needed null
#            rigs because they carry no skeleton, HERO does NOT);
#   extras = SH1X.mapRow {file, overlay, status, playback, rate,
#            kfStart, kfEnd} — the VERBATIM row as METADATA ONLY (the
#            owner's law split, the W114-R3 emission's per-animation
#            form);
#   samples = the unified keyframe-space decode (Anim_BonesUpdate
#            anim.c:71-179; the PoC's port sh1_anm.c:322-351 + :349-394):
#            kf < 676 -> HB_BASE.ANM clamped to its last kf; kf >= 676 ->
#            the map block (local kf-676, clamped to its last); the
#            translation int8<<scaleLog2 (channel 0: t[1]-=rootYOffset,
#            anim.c:142-145), the rotation int8<<5 -> the S M S-conjugated
#            quaternion; times = (kf-kfStart)/rate (the duration law,
#            Anim_TimestepGet anim.c:17-29).
# The table-less staged files (HB_MTS00/HB_MXS00/HB_DUMMY + the 11
# HB_WEP weapon files) have NO anim-info rows on the disc (the weapon
# block's rows are the engine's unported slots 57-75 region,
# weapon_anim_data.c — the W96 law) — they carry no samples of their own
# and stay raw-payload-only, REPORTED (never silently dropped).
# ---------------------------------------------------------------------------
KF_MAP_BASE = 676    # the map ANM block's global kf (FS_BUFFER_4; the
                     # DMS driver table's own mapAnmBaseKf, sh1_dms.c
                     # k_dmsTab rows; player_control.c:8290-8304)

MAP_INFOS_HEADER = None
def _load_map_infos_header():
    """src/sh1_anm_map_infos.h -> ({overlay: [rows]}, {file: overlay}).
    The generated per-map HARRY_M*_S*_ANIM_INFOS tables + the
    file->overlay registry (tools/gen_map_anim_infos.py — the
    func_8007E8C0 copy law, player_control.c:8193-8205).  The same
    parse tools/glb_rowanims_embed.py carries (the room emission's own
    source) — transcribed HERE because glb_rowanims_embed imports FROM
    this module (the import direction is fixed).  Row fields: playback,
    status, rate, kfStart, kfEnd (the s_AnimInfo layout, anim.h)."""
    global MAP_INFOS_HEADER
    if MAP_INFOS_HEADER is not None:
        return MAP_INFOS_HEADER
    path = os.path.join(os.path.dirname(__file__), "..", "src",
                        "sh1_anm_map_infos.h")
    txt = open(path, "r", encoding="utf-8").read()
    tables, registry = {}, {}
    for m in re.finditer(
            r"/\* (\w+) \((\w+)\) — (\d+) rows \*/\n"
            r"static const AnmInfo MI_(\w+)\[\] = \{\n(.*?)\n\};",
            txt, re.S):
        overlay, body = m.group(1), m.group(5)
        rows = []
        for line in body.splitlines():
            rm = re.match(r"^\{(.*)\},?$", line.strip())
            if not rm:
                continue
            fs = _split_fields(rm.group(1))
            if len(fs) != 7:
                continue
            st = re.match(r"ANIM_STATUS\((\d+), (\w+)\)", fs[1])
            rt = re.match(r"ANM_Q12\(([^)]*)\)", fs[4])
            if not st or not rt:
                continue          # the {0} zero rows / unparsable line
            rows.append({"playback": fs[0], "status": int(st.group(1)),
                         "rate": float(rt.group(1).rstrip("f")),
                         "kfStart": fs[5], "kfEnd": fs[6]})
        tables[overlay.lower()] = rows
    for m in re.finditer(r'\{ "(\w+\.ANM)", MI_(\w+), (\d+) \}', txt):
        # the registry's MI_<overlay> symbol IS the lowercase overlay
        # name (gen_map_anim_infos.py emits MI_<ov> with ov lowercase)
        registry[m.group(1)] = m.group(2).lower()
    if not tables or not registry:
        raise SystemExit("FATAL: %s parse failed (no tables/registry)" % path)
    MAP_INFOS_HEADER = (tables, registry)
    return MAP_INFOS_HEADER

def _split_fields(src):
    """Split a row initializer on depth-0 commas (ANIM_STATUS(...) args
    carry commas) — gen_map_anim_infos.py's own conv_row splitter."""
    fields, depth, cur = [], 0, ""
    for ch in src:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            fields.append(cur)
            cur = ""
        else:
            cur += ch
    fields.append(cur)
    return [f.strip() for f in fields]

def _map_frame_data(base_anm, base_bytes, map_bytes, kf):
    """(buffer, byte offset) of one GLOBAL kf — the unified keyframe
    addressing with the PoC's own clamp discipline (sh1_anm.c:322-351):
    kf >= 676 -> the map block (local = kf-676; >= usable -> the LAST map
    kf), when the block is loaded; kf < 676 -> the base file clamped to
    its last kf (the weapon gap 568..675 rides the same clamp).  The
    twin of tools/glb_rowanims_embed.py frame_offset."""
    if (map_bytes is not None and kf >= KF_MAP_BASE
            and len(map_bytes) >= base_anm.keyframe_data_size):
        usable = len(map_bytes) // base_anm.keyframe_data_size
        local = kf - KF_MAP_BASE
        if local >= usable:
            local = usable - 1          # the pad-slack read (B2-F1)
        return map_bytes, base_anm.keyframe_data_size * local
    kfb = kf
    if kfb > base_anm.keyframe_count - 1:
        kfb = base_anm.keyframe_count - 1
    return base_bytes, (base_anm.data_offset +
                        base_anm.keyframe_data_size * kfb)

def _decode_map_row(base_anm, base_bytes, map_bytes, ks, ke, rate):
    """One kf-ranged row -> (times, {bone: tra}, {bone: rot}) — the
    chara-GLB idiom EXACTLY (tools/ilm2gltf.py _emit_standard_
    animations: times=(kf-ks)/rate; translation int8<<scaleLog2 with
    channel 0's t[1]-=rootYOffset then engine_to_gltf (the (x,-y,-z)
    *SCALE frame); rotation int8<<5 -> the S M S-conjugated quaternion).
    Bones 1..boneCount-1; traIdx/rotIdx from the BASE bind poses (the map
    block rides the base file's bone tables — "one skeleton, two
    buffers", sh1_anm.c:121-127)."""
    kfs = list(range(ks, ke + 1))
    times = np.array([(kf - ks) / rate for kf in kfs], dtype=np.float32)
    tra, rot = {}, {}
    for b in range(1, base_anm.bone_count):
        ti = base_anm.bind_poses[b]["translationDataIdx"]
        ri = base_anm.bind_poses[b]["rotationDataIdx"]
        if ti >= 0:
            outs = []
            for kf in kfs:
                buf, off = _map_frame_data(base_anm, base_bytes,
                                           map_bytes, kf)
                t0 = off + ti * 3
                tv = [v << base_anm.scale_log2 for v in
                      struct.unpack_from("<3b", buf, t0)]
                if ti == 0:
                    tv[1] -= base_anm.root_y_offset   # anim.c:142-145
                outs.append([float(x) for x in
                             engine_to_gltf(np.array(tv,
                                                     dtype=np.float64))])
            tra[b] = np.array(outs, dtype=np.float32)
        if ri >= 0:
            outs = []
            for kf in kfs:
                buf, off = _map_frame_data(base_anm, base_bytes,
                                           map_bytes, kf)
                r0 = off + base_anm.translation_bone_count * 3 + ri * 9
                m9 = [v << 5 for v in
                      struct.unpack_from("<9b", buf, r0)]
                q = _quat_from_conjugated(m9)      # anim.c:160-161
                outs.append([float(x) for x in q])
            rot[b] = np.array(outs, dtype=np.float32)
    return times, tra, rot

def _emit_map_anm_animations(b, base_anm, base_bytes, node_of_bone):
    """Emit every staged map ANM's parsed keyframes as standard glTF
    animations[] entries on the Harry GLB (the W127 law — see the block
    comment above).  Returns ({fileName: clipCount}, [row-less files])
    for the emission report."""
    import base64
    _load_map_anm_embed()
    if not MAP_ANM_EMBED:
        return {}, []
    tables, registry = _load_map_infos_header()
    pb_of = {"anm_play_once": "once", "anm_play_loop": "loop",
             "anm_blend_linear": "blend"}
    per_file, rowless, total = {}, [], 0
    for ent in MAP_ANM_EMBED["files"]:
        fn = ent["file"]
        stem = fn[:-4].upper()                 # "HBM7_SLS" — the disc stem
        mb = base64.b64decode(ent["bytes"])
        if len(mb) < base_anm.keyframe_data_size:
            mb = None                          # never loaded (sh1_anm.c's
                                               # zero-byte class)
        ov = registry.get(fn)
        if ov is None or ov not in tables:
            # the table-less staged class (WEP/DUMMY/MTS00/MXS00): no
            # anim-info rows exist on the disc for these files — the raw
            # payload alone carries them (documented, never silent)
            rowless.append(fn)
            continue
        rows = tables[ov]
        emitted = 0
        for r in rows:
            if (r["kfStart"] == "ANM_NO_VALUE"
                    or r["kfEnd"] == "ANM_NO_VALUE"):
                continue          # the blend rows carry no own samples
            ks, ke = int(r["kfStart"]), int(r["kfEnd"])
            if r["rate"] <= 0 or ke < ks or ks < 0:
                continue          # the rate-0 static / negative class
            pb = pb_of.get(r["playback"])
            if pb is None:
                continue
            name = re.sub(r"[^A-Za-z0-9_.-]+", "_",
                          f"{stem}_st{r['status']}_{pb}")
            times, tra, rot = _decode_map_row(
                base_anm, base_bytes, mb, ks, ke, r["rate"])
            t_acc = b._accessor(times, 5126, "SCALAR", len(times),
                                name=f"{name}_t")
            # W118 anim-spec: the samplers ride the animation's OWN
            # samplers[] array and channel.sampler is the INTEGER index
            # into it (glTF 2.0 §5.23 — the standard-viewer law; an
            # inline-object channel.sampler makes three.js GLTFLoader
            # reject the whole GLB).  Identical (input, output,
            # interpolation) triples dedup to ONE sampler entry.
            channels, samplers, smp_of = [], [], {}
            def _sampler(inp, out):
                key = (inp, out, "LINEAR")
                if key not in smp_of:
                    smp_of[key] = len(samplers)
                    samplers.append({"input": inp, "output": out,
                                     "interpolation": "LINEAR"})
                return smp_of[key]
            for bn in range(1, base_anm.bone_count):
                if bn not in node_of_bone:
                    continue
                tgt = {"node": node_of_bone[bn]}
                if bn in tra:
                    o_acc = b._accessor(tra[bn], 5126, "VEC3",
                                        len(tra[bn]),
                                        name=f"{name}_b{bn}_t")
                    channels.append({"sampler": _sampler(t_acc, o_acc),
                                     "target": {**tgt,
                                                "path": "translation"}})
                if bn in rot:
                    o_acc = b._accessor(rot[bn], 5126, "VEC4",
                                        len(rot[bn]),
                                        name=f"{name}_b{bn}_r")
                    channels.append({"sampler": _sampler(t_acc, o_acc),
                                     "target": {**tgt,
                                                "path": "rotation"}})
            if channels:
                b.json.setdefault("animations", []).append({
                    "name": name, "channels": channels,
                    "samplers": samplers,
                    "extras": {"SH1X": {"mapRow": {
                        "file": fn, "overlay": ov.upper(),
                        "status": r["status"],
                        "playback": r["playback"], "rate": r["rate"],
                        "kfStart": ks, "kfEnd": ke,
                    }}},
                })
                emitted += 1
        per_file[fn] = emitted
        total += emitted
    return per_file, rowless


def _find(root, name):
    name_up = name.upper()
    for dirpath, _dirs, files in os.walk(root):
        for f in files:
            if f.upper() == name_up:
                return os.path.join(dirpath, f)
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ilm", help="input .ILM model file")
    ap.add_argument("--tim", help="input .TIM texture file")
    ap.add_argument("--anm", help="input .ANM animation file (skeleton source)")
    ap.add_argument("--out", help="output .glb path")
    ap.add_argument("--chara", help="decomp Chara enum name (the full "
                                    "CHARA_FILE_INFOS roster)")
    ap.add_argument("--model-idx", type=int, default=0,
                    help="chara model VRAM slot 0..3 (Chara_FsImageCalc)")
    ap.add_argument("--all-chara", metavar="INPUT_DIR",
                    help="emit every chara of CHARA_FILE_INFOS whose "
                         "ILM+TIM+ANM trio resolves under INPUT_DIR")
    ap.add_argument("--outdir", default="glbs_chara")
    ap.add_argument("--json-out", help="write the emission report JSON here")
    ap.add_argument("--decomp", default=DECOMP_ROOT,
                    help="silent-hill-decomp root (the live CHARA_FILE_"
                         "INFOS roster parse)")
    args = ap.parse_args()

    roster = _roster_or_die(args.decomp)
    vtable = load_voice_table()
    made = []
    if args.all_chara:
        root = args.all_chara
        # W128-A1: the voice payload decode's XA roots — the rip root's
        # own XA/ dir FIRST (the owner's "optimized to run in the default
        # game rip directory" law), the tracked input/xa the fallback.
        # Without this the 4 untracked XA files (15_07496, 20_06552,
        # 25_03904, 30_04056 — 432 voice lines) embed data-only.
        for xd in ("XA", "xa"):
            set_voice_xa_roots([os.path.join(os.path.abspath(root), xd)])
        skips = []
        # W118: THE CHARA-GLB NAMING LAW (the owner's directive, verbatim:
        # "you must ensure the glbs outputted by the scripts are named
        # correctly according to decomp (i.e DummyDoctor.glb is made up
        # and should be named appropriately)").  A chara GLB is named by
        # its source .ILM file basename — the SAME law the room GLBs
        # follow (ER04FD.glb from ER04FD.IPD, ipd2gltf's --input rip-root
        # mode).  CHARA_FILE_INFOS maps 44 e_CharaId rows onto (ANM, ILM,
        # TIM) triples in which five pairs SHARE one modelFileIdx
        # (chara_file_infos.c): DummyNurse :25 + DummyDoctor :27 ->
        # DUMMY.ILM, Cybil :34 + EndingCybil :35 -> SIBYL.ILM, Dahlia :38
        # + EndingDahlia :39 -> DARIA.ILM, Kaufmann :46 + EndingKaufmann
        # :47 -> KAU.ILM, MonsterIncubator :31 + Incubator :44 ->
        # MAR.ILM.  The roster rows sharing an ILM emit exactly ONE
        # <ILM-stem>.glb: the e_CharaId-first row with a resolving trio is
        # the PRIMARY (its ILM/TIM/ANM build the GLB), every other sharer
        # FOLDS INTO IT (emit_chara's fold=): its own ANM set (the glTF
        # animations[] + the aliasAnms raw payload — SBL2/DA2/KAU2 are the
        # sharers' own animFileIdx files), its own XA voicelines and its
        # charaId row (the charaIds metadata — the players resolve spawns
        # by e_CharaId through it).  NO made-up <CharaName>.glb is ever
        # emitted — DummyDoctor.glb / EndingCybil.glb / EndingDahlia.glb /
        # EndingKaufmann.glb / Incubator.glb are retired (the 43-GLB
        # corpus becomes the 38 disc-true one).
        trios = []       # (name, info, ilm_p, tim_p, anm_p) in charaId order
        for name, info in sorted(roster.items(), key=lambda kv: kv[1].get("charaId") or 0):
            # W115: the TIM-model row class.  The None placeholder (:9)
            # and Padlock (:53) rows carry FILE_1ST_2ZANKO80_TIM as their
            # animFileIdx AND modelFileIdx AND textureFileIdx
            # (chara_file_infos.c) — a TIM (magic 0x10, tim.h) can never
            # be an s_LmHeader (magic '0', lm.h:7).  The game itself never
            # IlmFile-loads these rows (player.c:926 just sets the id for
            # the knife-break padlock; the 1ST TIM rides its own overlay
            # path).  A full rip STAGES 1ST/2ZANKO80.TIM, so the trio
            # resolves and emit_chara would open a TIM as an ILM — the CI
            # glb-factory crash (run #875).  SKIP loudly, do not convert.
            if (info["modelFile"] or "").upper().endswith(".TIM"):
                print(f"SKIP {name:16s} (modelFile {info['modelFile']} is a "
                      f"TIM, not an ILM — the None/Padlock placeholder row "
                      "class, chara_file_infos.c:9/:53; the engine loads "
                      "these rows through the 1ST TIM overlay, never "
                      "IlmFile)")
                continue
            ilm_p = _find(root, info["modelFile"] or "")
            # W110-C: the NO_VALUE-texture rows (DummyNurse/DummyDoctor —
            # textureFileIdx == NO_VALUE, the decomp's own table) carry no
            # TIM by DESIGN (draw.c:1192-1195 never reads one) — they
            # convert TIM-less (the materialless emission), NOT a skip
            no_value_tex = (info.get("textureFileIdx") == "NO_VALUE"
                            or (info["textureFile"] or "").upper() == "NO_VALUE")
            tim_p = None if no_value_tex else \
                _find(root, info["textureFile"] or "")
            anm_p = _find(root, info["animFile"] or "")
            if not ilm_p:
                skips.append((name, info["modelFile"], info["textureFile"],
                              info["animFile"]))
                continue
            trios.append((name, info, ilm_p, tim_p, anm_p,
                          bool(anm_p), tim_p is not None or no_value_tex))
        # group the rows by their ILM stem (the shared-model sets)
        groups = {}
        for t in trios:
            stem = os.path.basename(t[2])[:-4]
            groups.setdefault(stem, []).append(t)
        for stem, rows in sorted(
                groups.items(),
                key=lambda kv: kv[1][0][1].get("charaId") or 0):
            # the PRIMARY: the e_CharaId-first row whose full trio
            # resolves (charaId order is the roster's own — Cybil claims
            # SIBYL.ILM before EndingCybil, MonsterIncubator claims
            # MAR.ILM before Incubator, exactly the disc's load order)
            primary = next((t for t in rows if t[5] and t[6]), None)
            if primary is None:
                for t in rows:
                    skips.append((t[0], t[1]["modelFile"],
                                  t[1]["textureFile"], t[1]["animFile"]))
                continue
            name, info, ilm_p, tim_p, anm_p = primary[:5]
            fold = []
            for t in rows:
                if t is primary:
                    continue
                aname, ainfo = t[0], t[1]
                # the same-model guard: the sharer rows share the ILM and
                # (per chara_file_infos.c) the TIM too — a differing
                # modelFile/textureFile is a roster bug, never a fold
                if ((ainfo["modelFile"] or "").upper()
                        != (info["modelFile"] or "").upper()
                        or (ainfo["textureFile"] or "").upper()
                        != (info["textureFile"] or "").upper()):
                    raise ValueError(
                        f"fold {aname} on {stem}: modelFile/textureFile "
                        f"{ainfo['modelFile']}/{ainfo['textureFile']} != "
                        f"the primary's {info['modelFile']}/"
                        f"{info['textureFile']} (chara_file_infos.c's "
                        f"sharer rows share both)")
                same_anm = ((ainfo["animFile"] or "").upper()
                            == (info["animFile"] or "").upper())
                # t = (name, info, ilm_p, tim_p, anm_p, has_anm, has_tim):
                # the alias's OWN ANM is t[4] (t[3] is its TIM — the
                # identical trio layout caught by the full-rip run: the
                # fold opened SIBYL.TIM as an ANM)
                fent = {"name": aname, "info": ainfo,
                        "anm_path": (None if same_anm else t[4]),
                        "same_anm": same_anm}
                if not same_anm and not t[4]:
                    # the alias's OWN ANM is not staged under the rip:
                    # the charaId row still folds (the metadata law), the
                    # ANM payload is a LOUD skip — never a silent loss
                    fent["anm_missing"] = True
                    print(f"FOLD-SKIP {aname:16s} on {stem} (its own ANM "
                          f"{ainfo['animFile']} is not staged under {root} "
                          "— the charaId row folds, the ANM payload does "
                          "not)")
                fold.append(fent)
            out = os.path.join(args.outdir, stem + ".glb")
            r = emit_chara(ilm_p, tim_p, anm_p, out, name, args.model_idx,
                           roster=roster, voice_table=vtable,
                           decomp_root=args.decomp, fold=fold)
            made.append(r)
            nv = sum(1 for v in r.get("voices", []) if v.get("payload"))
            foldnote = "".join(
                f"+{f2['name']}({f2['info']['animFile']}"
                f"{', same ANM' if f2.get('same_anm') else ''}"
                f"{', ANM MISSING' if f2.get('anm_missing') else ''})"
                for f2 in fold)
            print(f"{name:16s} {stem}.glb: {r['models']} models "
                  f"{r['bones']} bones {r['packs']} packs {r['vertices']} "
                  f"verts {r['indices']} idx variants={r['variants']} "
                  f"anmRaw={r.get('anmRawSize')}B kf={r.get('keyframes')} "
                  f"anims={r.get('standardAnimations')}"
                  f"+{r.get('aliasAnimations') or {}} "
                  f"voices={nv}/{len(r.get('voices', []))}"
                  + (f" mapAnims={r.get('mapAnimsEmbedded')}"
                     f" mapClips={r.get('mapAnimClipsTotal')}"
                     if r.get('mapAnimsEmbedded') else "")
                  + (f"  [fold: {foldnote}]" if fold else ""))
        for s in skips:
            note = ("the trio is not staged under the input dir — the rip "
                    "does not carry " + str(s[1]))
            print(f"SKIP {s[0]:16s} (no trio under {root}: ilm={s[1]} "
                  f"tim={s[2]} anm={s[3]}) — {note}")
    else:
        if not (args.ilm and args.anm and args.out and args.chara):
            ap.error("--ilm --anm --out --chara required (or --all-chara) "
                      "(--tim optional — the NO_VALUE-texture rows convert "
                      "materialless)")
        made.append(emit_chara(args.ilm, args.tim, args.anm, args.out,
                              args.chara, args.model_idx, roster=roster,
                              voice_table=vtable, decomp_root=args.decomp))
    if args.json_out:
        with open(args.json_out, "w") as f:
            json.dump(made, f, indent=1)
    print(json.dumps([{k: v for k, v in m.items()
                       if k not in ("voices", "keyframes")} for m in made],
                     indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
