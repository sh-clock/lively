/* ==================================================================== */
/* W80 (MapDataRun) — the SH1X.mapData RUNTIME CONSUMPTION.             */
/*                                                                      */
/* The data side is W76-W78: tools/gen_map_data.py ->                   */
/* tools/map_data_table.json -> scenes[0].extras.SH1X.mapData on the   */
/* 92 GLBs (ipd2gltf.py:_room_mapdata 9103, build_sh1x 9149).          */
/* The PLAYERS did not consume it — this component is the verbatim      */
/* consumption path for the render engine (no player controller):      */
/*                                                                      */
/*  (a) the parse into ENGINE STATE — the decomp's data layouts packed  */
/*      VERBATIM (s_MapPoint2d / s_CollisionTrigger / s_SpeedZone /     */
/*      s_EventData / s_SpawnInfo; map.h + collision/trigger.h) + the  */
/*      two runtime queries ported from the decomp: the nearby-trigger  */
/*      collect (Collision_NearbyTriggersGet, collision.c:44-81) and    */
/*      the speed-zone lookup (Map_SpeedZoneTypeGet, draw.c:146-175).   */
/*  (b) the --map-data-debug overlay — the trigger rects / speed zones  */
/*      / map points at the WORLD positions the decomp derives (the    */
/*      trigger AABBs of trigger.c:113-116, the TouchAabb half-extent  */
/*      rects and the TouchObb/TouchObbFacing door slabs of            */
/*      events_main.c:119-134/346-393, the speed-zone rects), for pose */
/*      checks and the chase-camera speed hints.                       */
/*  (c) the chara spawn exec — Game_NpcRoomInitSpawn's slot derivation  */
/*      (npc_main.c:58-161) placing the ACTOR INSTANCES engine-fresh   */
/*      (the gameplay-only skips, all engine-fresh by construction:   */
/*      :91/:93-96/:99-101 the vblank + npcFlags + savegame gates,     */
/*      :108 the difficulty gate, :113-120 the 22 m player proximity,  */
/*      :122-125 the free-slot search, :149-150 the floor height via   */
/*      Collision_SurfaceGet — the W188 render-mesh floor probe        */
/*      stands in, sh1x_mapdata_floor_at below; ALSO the :79-85       */
/*      cond==false arm's Game_RadioNoiseReset + the npcSpawnEvent     */
/*      callback chain (gameplay callbacks — no radio/spawn-event     */
/*      runtime in a render engine) and the :154-157 SET_FLAG         */
/*      (npcFlags)/field_228C/AnimFlag_Visible write-backs (engine      */
/*      bookkeeping for the spawned NPC's own update, which the       */
/*      render engine does not run — the actor instances are drawn     */
/*      from the exec'd slot state itself). The worklog's W80 record   */
/*      carries the audit).                                            */
/*                                                                      */
/* COORDINATE FRAME: the mapData units are the decomp's own (q19_12     */
/* meters in the decomp world frame). The GLB's vertices are the SAME   */
/* world mapped (x,-y,-z) (ipd2gltf.py:_instance_marker_matrix 8359-    */
/* 8373: R*local + t + MAP_CELL*chunk, then (x,-y,-z)*SCALE), so this   */
/* component draws/queries at glTF (X, y, -Z).                          */
/* ==================================================================== */

/* ---- the decomp enum token tables (the verbatim enum orders) -------- */

/* e_CharaId (include/bodyprog/chara/chara.h:67-138) */
static const struct { int id; const char *name; } SH1X_CHARA_IDS[] = {
    { 0,  "None"},            { 1,  "Harry"},
    { 2,  "AirScreamer"},     { 3,  "NightFlutter"},
    { 4,  "Groaner"},         { 5,  "Wormhead"},
    { 6,  "LarvalStalker"},   { 7,  "Stalker"},
    { 8,  "GreyChild"},       { 9,  "Mumbler"},
    { 10, "HangedScratcher"}, { 11, "Creeper"},
    { 12, "Romper"},          { 13, "Chicken"},
    { 14, "SplitHead"},       { 15, "Floatstinger"},
    { 16, "PuppetNurse"},     { 17, "DummyNurse"},
    { 18, "PuppetDoctor"},    { 19, "DummyDoctor"},
    { 20, "Twinfeeler"},      { 21, "Bloodsucker"},
    { 22, "Incubus"},         { 23, "MonsterIncubator"},
    { 24, "MonsterCybil"},    { 25, "LockerDeadBody"},
    { 26, "Cybil"},           { 27, "EndingCybil"},
    { 28, "Cheryl"},          { 29, "Cat"},
    { 30, "Dahlia"},          { 31, "EndingDahlia"},
    { 32, "Lisa"},            { 33, "BloodyLisa"},
    { 34, "Alessa"},          { 35, "GhostChildAlessa"},
    { 36, "Incubator"},       { 37, "BloodyIncubator"},
    { 38, "Kaufmann"},        { 39, "EndingKaufmann"},
    { 40, "Flauros"},         { 41, "LittleIncubus"},
    { 42, "GhostDoctor"},     { 43, "Parasite"},
    { 44, "Padlock"},
};
static int sh1x_chara_id(const char *tok) {
    /* "Chara_Stalker" -> 7 (the e_CharaId value); -1 when unknown.
     * Chara_GreyChildOrMumbler is the VERSION_REGION_IS(NTSC) alias
     * (chara.h:130-133) = Chara_GreyChild on NTSC — the census profile
     * the tables were generated for (VER_USA, gen_map_data.py) */
    if (!tok || strncmp(tok, "Chara_", 6) != 0) return -1;
    if (!strcmp(tok + 6, "GreyChildOrMumbler")) return 8;
    for (size_t k = 0; k < sizeof(SH1X_CHARA_IDS) / sizeof(SH1X_CHARA_IDS[0]); k++)
        if (!strcmp(tok + 6, SH1X_CHARA_IDS[k].name))
            return SH1X_CHARA_IDS[k].id;
    return -1;
}
static const char *sh1x_chara_name(int id) {
    for (size_t k = 0; k < sizeof(SH1X_CHARA_IDS) / sizeof(SH1X_CHARA_IDS[0]); k++)
        if (SH1X_CHARA_IDS[k].id == id) return SH1X_CHARA_IDS[k].name;
    return "?";
}

/* e_PaperMapIdx (map.h:74-101). The GLB carries the BARE member name
 * ("OldTown" — gen_map_data.py:215 `PaperMapIdx_(\\w+)` group(1)), not
 * the full enumerator; the resolver takes either form. */
static const struct { int idx; const char *name; } SH1X_PAPER_MAPS[] = {
    { 0, "OtherPlaces"},    { 1, "OldTown"},       { 2, "FogCentralTown"},
    { 3, "AltCentralTown"},  { 4, "ResortTown"},    { 5, "FogSchoolBF"},
    { 6, "FogSchool1F"},     { 7, "FogSchool2F"},   { 8, "FogSchoolRF"},
    { 9, "AltSchoolBF"},     {10, "AltSchool1F"},   {11, "AltSchool2F"},
    {12, "AltSchoolRF"},     {13, "FogSewer1F"},   {14, "FogSewer2F"},
    {15, "AltSewer"},        {16, "FogHospitalBF"},{17, "FogHospital1F"},
    {18, "FogHospital2F"},   {19, "FogHospital3F"},{20, "AltHospitalBF"},
    {21, "AltHospital1F"},   {22, "AltHospital2F"},{23, "AltHospital3F"},
    {24, "24"},
};
static int sh1x_paper_map_idx(const char *tok) {
    if (!tok) return 0;
    if (strncmp(tok, "PaperMapIdx_", 12) == 0) tok += 12;
    for (size_t k = 0; k < sizeof(SH1X_PAPER_MAPS) / sizeof(SH1X_PAPER_MAPS[0]); k++)
        if (!strcmp(tok, SH1X_PAPER_MAPS[k].name))
            return SH1X_PAPER_MAPS[k].idx;
    return 0;
}

/* e_EventTriggerType (map.h:149-157: EndOfArray NO_VALUE) */
static int sh1x_trigger_type(const char *tok) {
    if (!tok) return 0;
    if (!strcmp(tok, "EventTriggerType_EndOfArray"))  return -1;
    if (!strcmp(tok, "EventTriggerType_Tick"))        return 0;
    if (!strcmp(tok, "EventTriggerType_TouchAabb"))   return 1;
    if (!strcmp(tok, "EventTriggerType_TouchFacing")) return 2;
    if (!strcmp(tok, "EventTriggerType_TouchObbFacing")) return 3;
    if (!strcmp(tok, "EventTriggerType_TouchObb"))    return 4;
    return 0;
}
/* e_EventActivationType (map.h:140-146) */
static int sh1x_activation_type(const char *tok) {
    if (!tok) return 0;
    if (!strcmp(tok, "EventActivationType_Exclusive")) return 1;
    if (!strcmp(tok, "EventActivationType_Button"))    return 2;
    if (!strcmp(tok, "EventActivationType_Item"))     return 3;
    return 0;
}
/* e_SysState (game.h:135-152) */
static int sh1x_sys_state(const char *tok) {
    if (!tok) return 0;
    if (!strcmp(tok, "SysState_OptionsMenu"))    return 1;
    if (!strcmp(tok, "SysState_StatusMenu"))     return 2;
    if (!strcmp(tok, "SysState_MapScreen"))      return 3;
    if (!strcmp(tok, "SysState_Fmv"))             return 4;
    if (!strcmp(tok, "SysState_LoadOverlay"))     return 5;
    if (!strcmp(tok, "SysState_LoadRoom"))        return 6;
    if (!strcmp(tok, "SysState_ReadMessage"))     return 7;
    if (!strcmp(tok, "SysState_SaveMenu0"))      return 8;
    if (!strcmp(tok, "SysState_SaveMenu1"))      return 9;
    if (!strcmp(tok, "SysState_EventCallback"))   return 10;
    if (!strcmp(tok, "SysState_EventSetFlag"))    return 11;
    if (!strcmp(tok, "SysState_EventPlaySound"))  return 12;
    if (!strcmp(tok, "SysState_GameOver"))       return 13;
    if (!strcmp(tok, "SysState_GamePaused"))     return 14;
    if (!strcmp(tok, "SysState_Invalid"))        return 15;
    return 0; /* SysState_Gameplay */
}
/* e_AreaTransitionFlags (map.h:160-166) */
static int sh1x_transition_flags(const char *tok) {
    if (!tok) return 0;
    if (!strcmp(tok, "AreaTransitionFlag_UnfreezeWorld"))      return 1 << 0;
    if (!strcmp(tok, "AreaTransitionFlag_SkipFadeIn"))         return 1 << 1;
    if (!strcmp(tok, "AreaTransitionFlag_SkipAmbienceUpdate")) return 1 << 2;
    return 0;
}
/* e_MapIdx (map.h:24-71) */
static int sh1x_map_idx(const char *tok) {
    static const char *names[45] = {
        "MAP0_S00","MAP0_S01","MAP0_S02","MAP1_S00","MAP1_S01","MAP1_S02",
        "MAP1_S03","MAP1_S04","MAP1_S05","MAP1_S06","MAP2_S00","MAP2_S01",
        "MAP2_S02","MAP2_S03","MAP2_S04","MAP3_S00","MAP3_S01","MAP3_S02",
        "MAP3_S03","MAP3_S04","MAP3_S05","MAP3_S06","MAP4_S00","MAP4_S01",
        "MAP4_S02","MAP4_S03","MAP4_S04","MAP4_S05","MAP4_S06","MAP5_S00",
        "MAP5_S01","MAP5_S02","MAP5_S03","MAP6_S00","MAP6_S01","MAP6_S02",
        "MAP6_S03","MAP6_S04","MAP6_S05","MAP7_S00","MAP7_S01","MAP7_S02",
        "MAP7_S03","MAPT_S00","MAPX_S00"};
    if (!tok) return 0;
    if (strncmp(tok, "MapIdx_", 7) != 0) return 0;
    for (int k = 0; k < 45; k++)
        if (!strcmp(tok + 7, names[k])) return k;
    return 0;
}
/* e_GameDifficulty (game.h:164-169) */
static int sh1x_game_difficulty(const char *tok) {
    if (!tok) return 0;
    if (!strcmp(tok, "GameDifficulty_Easy")) return -1;
    if (!strcmp(tok, "GameDifficulty_Hard")) return 1;
    return 0; /* GameDifficulty_Normal */
}
/* e_InvItemId (items/items.h:57-169) — the u8 @6 of s_EventData (the
 * mapEvents' requiredItemId tokens are full member names, so the
 * verbatim value needs the table; the map-event domain = the key/puzzle
 * members, the table carries the whole enum) */
static const struct { int id; const char *name; } SH1X_INV_ITEM_IDS[] = {
    {  0, "Unequipped"},
    { 32, "HealthDrink"},   { 33, "FirstAidKit"},    { 34, "Ampoule"},
    { 64, "LobbyKey"},      { 65, "HouseKey"},       { 66, "KeyOfLion"},
    { 67, "KeyOfWoodman"},  { 68, "KeyOfScarecrow"}, { 69, "LibraryReserveKey"},
    { 70, "ClassroomKey"},   { 71, "KGordonKey"},    { 72, "DrawbridgeKey"},
    { 73, "BasementKey"},   { 74, "BasementStoreroomKey"},
    { 75, "ExaminationRoomKey"}, { 76, "AntiqueShopKey"}, { 77, "SewerKey"},
    { 78, "KeyOfOphiel"},   { 79, "KeyOfHagith"},    { 80, "KeyOfPhaleg"},
    { 81, "KeyOfBethor"},   { 82, "KeyOfAratron"},   { 83, "NoteToSchool"},
    { 84, "NoteDoghouse"},  { 85, "PictureCard"},    { 87, "SewerExitKey"},
    { 88, "ChannelingStone"},
    { 96, "Chemical"},      { 97, "GoldMedallion"},  { 98, "SilverMedallion"},
    { 99, "RubberBall"},    {100, "Flauros"},       {101, "PlasticBottle"},
    {102, "UnknownLiquid"}, {103, "PlateOfTurtle"},  {104, "PlateOfHatter"},
    {105, "PlateOfCat"},    {106, "PlateOfQueen"},   {107, "BloodPack"},
    {108, "DisinfectingAlcohol"}, {109, "Lighter"}, {110, "VideoTape"},
    {112, "KaufmannKey"},   {113, "Receipt"},        {114, "SafeKey"},
    {115, "Magnet"},        {116, "MotorcycleKey"},  {117, "BirdCageKey"},
    {118, "Pliers"},        {119, "Screwdriver"},   {120, "Camera"},
    {121, "RingOfContract"},{122, "StoneOfTime"},    {123, "AmuletOfSolomon"},
    {124, "CrestOfMercury"},{125, "Ankh"},           {126, "DaggerOfMelchior"},
    {127, "DiskOfOuroboros"},
    {128, "KitchenKnife"},  {129, "SteelPipe"},      {130, "RockDrill"},
    {132, "Hammer"},        {133, "Chainsaw"},       {134, "Katana"},
    {135, "Axe"},
    {160, "Handgun"},       {161, "HuntingRifle"},   {162, "Shotgun"},
    {163, "HyperBlaster"},
    {164, "CutscenePhone"}, {165, "CutsceneFlauros"},
    {166, "CutsceneAglaophotis"}, {167, "CutscenePlasticBottle"},
    {168, "CutsceneBaby"},  {169, "CutsceneBloodPack"},
    {192, "HandgunBullets"},{193, "RifleShells"},   {194, "ShotgunShells"},
    {224, "Flashlight"},    {225, "PocketRadio"},   {226, "GasolineTank"},
};
static int sh1x_inv_item_id(const char *tok) {
    /* "InvItemId_SafeKey" -> 114; 0 (InvItemId_Unequipped) when unknown */
    if (!tok || strncmp(tok, "InvItemId_", 10) != 0) return 0;
    for (size_t k = 0;
         k < sizeof(SH1X_INV_ITEM_IDS) / sizeof(SH1X_INV_ITEM_IDS[0]); k++)
        if (!strcmp(tok + 10, SH1X_INV_ITEM_IDS[k].name))
            return SH1X_INV_ITEM_IDS[k].id;
    return 0;
}
/* e_SpeedZoneType: the GLB carries the token WITHOUT the
 * SpeedZoneType_ prefix (gen_map_data.py:169 strips it) */
static int sh1x_speed_zone_type(const char *tok) {
    if (!tok) return 0;
    if (!strcmp(tok, "Normal")) return 1;
    if (!strcmp(tok, "Fast"))   return 2;
    return 0; /* Slow */
}

/* ---- the decomp packing helpers ------------------------------------- */
/* TO_FIXED (fixed_point.h:30-31): (s32)((x) * (1 << shift)) — the map
 * tables' literals are FLOATS, so the multiply is SINGLE precision and
 * the cast truncates toward 0. The JSON carries the source decimal as a
 * double, so the repack must round to float32 FIRST and multiply in
 * float — the plain double path diverges by 1 q12 unit on literals
 * whose float32 rounding lands exactly on a 1/4096 grid point (e.g.
 * map2_s00/map_points.h Q12(345.26f): float32(345.26) = 345.260009765625
 * = 1414185/4096 exactly, so the decomp word is 1414185 while the
 * double path truncates 1414184.96 -> 1414184; same for Q12(299.51f) —
 * the W94-D triggers audit's D/q12f/float-precision check). */
static int sh1x_q12f(double m) { return (int)((float)m * 4096.0f); }

/* e_LoadingScreenId (game_boot.h:6-11) — the GLB carries the bare
 * member name (gen_map_data.py's `LoadingScreenId_(\w+)` group(1)),
 * the same convention as the paperMapIdx token. */
static int sh1x_loading_screen_id(const char *tok) {
    if (!tok) return 0;
    if (!strcmp(tok, "PlayerRun"))         return 1;
    if (!strcmp(tok, "BackgroundTexture")) return 2;
    if (!strcmp(tok, "StageString"))       return 3;
    return 0; /* LoadingScreenId_None */
}

/* s_CollisionTrigger (trigger.h:34-43) — the 32-bit packing:
 * isEndOfArray:1 | positionX:10 | positionZ:10 | sizeX:4 | sizeZ:4 |
 * height:3. Explicit masks (LSB-first, the PSYQ + little-endian gcc
 * allocation) so the layout is compiler-independent. */
static unsigned sh1x_ct_pack(int end, int x, int z, int szx, int szz, int h) {
    return (unsigned)((end & 1) |
                      ((x   & 0x3FF) << 1) |
                      ((z   & 0x3FF) << 11) |
                      ((szx & 0xF)   << 21) |
                      ((szz & 0xF)   << 25) |
                      ((unsigned)(h & 0x7) << 29));
}
static int sh1x_ct_end(unsigned raw)     { return (int)(raw & 1u); }
static int sh1x_ct_x(unsigned raw) {   /* 10-bit two's complement */
    int v = (int)((raw >> 1) & 0x3FF);
    if (v & 0x200) v -= 0x400;
    return v;
}
static int sh1x_ct_z(unsigned raw) {
    int v = (int)((raw >> 11) & 0x3FF);
    if (v & 0x200) v -= 0x400;
    return v;
}
static int sh1x_ct_size_x(unsigned raw) { return (int)((raw >> 21) & 0xF); }
static int sh1x_ct_size_z(unsigned raw) { return (int)((raw >> 25) & 0xF); }
static int sh1x_ct_height(unsigned raw) { return (int)((raw >> 29) & 0x7); }
/* TRIGGER_HEIGHT_GET (trigger.c:21-22): the half-meter steps decode to
 * the ceiling height -(steps/2 + 1.5) m */
static float sh1x_ct_ceiling_m(unsigned raw) {
    int steps = sh1x_ct_height(raw);
    return -(float)steps * 0.5f - 1.5f;
}

/* ==================================================================== */
/* (a) THE PARSE — SH1X.mapData -> engine state (called by sh1x_load)   */
/* ==================================================================== */
static void sh1x_mapdata_parse(Sh1x *sx, const JValue *sh) {
    Sh1xMapData *md = &sx->mapData;
    const JValue *m = jget(sh, "mapData");
    if (!m || m->type != JV_OBJ) return;
    md->hasMapData = 1;
    snprintf(md->overlay, sizeof(md->overlay), "%s", jstr(m, "overlay", ""));
    snprintf(md->mapType, sizeof(md->mapType), "%s", jstr(m, "mapType", ""));

    /* speedZones — s_SpeedZone (map.h:260-269), the map TYPE's table
     * (the SPEED_ZONES_* tables map_info.c:403-513, bound by
     * MAP_INFOS[tag].speedZones at map_info.c:515-531) */
    {
        const JValue *zs = jarr(m, "speedZones");
        int n = jcount(zs);
        for (int k = 0; k < n && md->nSpeedZones < SH1X_MAX_SPEED_ZONES; k++) {
            const JValue *z = jat(zs, k);
            if (!z) continue;
            Sh1xSpeedZone *o = &md->speedZones[md->nSpeedZones++];
            o->type = sh1x_speed_zone_type(jstr(z, "type", ""));
            /* the GLB emits the Q4 literal decoded to meters — repack the
             * q11_4 (TO_FIXED <<4, gen_map_data.py:135-141 q4) */
            o->minX = sh1x_q12f(jnum(z, "minX", 0.0)) / 256;
            o->maxX = sh1x_q12f(jnum(z, "maxX", 0.0)) / 256;
            o->minZ = sh1x_q12f(jnum(z, "minZ", 0.0)) / 256;
            o->maxZ = sh1x_q12f(jnum(z, "maxZ", 0.0)) / 256;
        }
    }

    /* mapPoints — s_MapPoint2d (map.h:365-376) */
    {
        const JValue *ps = jarr(m, "mapPoints");
        int n = jcount(ps);
        for (int k = 0; k < n && md->nPoints < SH1X_MAX_MAP_POINTS; k++) {
            const JValue *p = jat(ps, k);
            if (!p) continue;
            Sh1xMapPoint *o = &md->points[md->nPoints++];
            o->x = sh1x_q12f(jnum(p, "positionX", 0.0));
            o->z = sh1x_q12f(jnum(p, "positionZ", 0.0));
            /* the @4 u32 (map.h:368-373): paperMapIdx:5 | field_4_5:4 |
             * loadingScreenId:3 | unused:4 | triggerParam0:8 (q24_8) |
             * triggerParam1:8 — an absent field is the C zero-init 0.
             * W94-D: field_4_5 (the 0x4+5:4 id bitfield, map.h:369 — the
             * W89c4 schema-3 field) and loadingScreenId (map.h:370,
             * e_LoadingScreenId game_boot.h:6-11) are now packed too —
             * the word is the verbatim decomp @4 u32 for every record
             * (31 field_4_5 + 1 loadingScreenId uses across the 43
             * overlays previously packed as 0). */
            const char *pm = jstr(p, "paperMapIdx", NULL);
            int paperIdx = pm ? sh1x_paper_map_idx(pm) : 0;
            int f45 = jint(p, "field_4_5", 0);
            int lsi = sh1x_loading_screen_id(
                jstr(p, "loadingScreenId", NULL));
            int tp0 = jint(p, "triggerParam0", 0);
            int tp1 = jint(p, "triggerParam1", 0);
            o->packed4 = ((unsigned)(paperIdx & 0x1F)) |
                         (((unsigned)(f45 & 0xF)) << 5) |
                         (((unsigned)(lsi & 0x7)) << 9) |
                         (((unsigned)(tp0 & 0xFF)) << 16) |
                         (((unsigned)(tp1 & 0xFF)) << 24);
            snprintf(o->paperMap, sizeof(o->paperMap), "%s", pm ? pm : "");
        }
    }

    /* collisionTriggers — s_CollisionTrigger (trigger.h:34-43). The GLB
     * emits the unpacked C initializer fields; this packs the verbatim
     * 32-bit word (the ripper drops the isEndOfArray terminator record,
     * gen_map_data.py:242-243 — so no end bit is ever set here). */
    {
        const JValue *ts = jarr(m, "collisionTriggers");
        int n = jcount(ts);
        for (int k = 0; k < n && md->nCollTriggers < SH1X_MAX_COLL_TRIGGERS;
             k++) {
            const JValue *t = jat(ts, k);
            if (!t) continue;
            md->collTriggers[md->nCollTriggers++].raw = sh1x_ct_pack(
                0,
                jint(t, "positionX", 0),
                jint(t, "positionZ", 0),
                jint(t, "sizeX", 0),
                jint(t, "sizeZ", 0),
                jint(t, "height", 0));
        }
    }

    /* mapEventFuncs — g_MapEventFuncs[] (map.h:451): names in table
     * order, "" for NULL. SysState_EventCallback eventParam indexes it
     * (game_sys_states.c:806-813). */
    {
        const JValue *fs = jarr(m, "mapEventFuncs");
        int n = jcount(fs);
        for (int k = 0; k < n && md->nEventFuncs < SH1X_MAX_EVENT_FUNCS; k++) {
            const JValue *f = jat(fs, k);
            snprintf(md->eventFuncs[md->nEventFuncs++],
                     sizeof(md->eventFuncs[0]), "%s",
                     (f && f->type == JV_STR) ? f->str : "");
        }
    }

    /* mapEvents — s_EventData (map.h:379-395), the 12-byte layout */
    {
        const JValue *es = jarr(m, "mapEvents");
        int n = jcount(es);
        for (int k = 0; k < n && md->nEvents < SH1X_MAX_MAP_EVENTS; k++) {
            const JValue *e = jat(es, k);
            if (!e) continue;
            Sh1xMapEvent *o = &md->events[md->nEvents++];
            int sfxPairLocal = 0;   /* the packed @8 sfxPairIdx:5 write */
            /* the flag tokens stay verbatim (the savegame domain);
             * plain EventFlag_NNN resolve to the s16 */
            const char *rq = jstr(e, "requiredFlag", "");
            const char *cm = jstr(e, "completeFlag", "");
            snprintf(o->tokReq, sizeof(o->tokReq), "%s", rq);
            snprintf(o->tokCmp, sizeof(o->tokCmp), "%s", cm);
            o->requiredFlagIdx = !strncmp(rq, "EventFlag_", 10) &&
                                         rq[10] >= '0' && rq[10] <= '9'
                                     ? (short)atoi(rq + 10) : -1;
            o->completeFlagIdx = !strncmp(cm, "EventFlag_", 10) &&
                                         cm[10] >= '0' && cm[10] <= '9'
                                     ? (short)atoi(cm + 10) : -1;
            if (!strcmp(rq, "EventFlag_None")) o->requiredFlagIdx = 0;
            if (!strcmp(cm, "EventFlag_None")) o->completeFlagIdx = 0;
            o->f4 = ((unsigned)(sh1x_trigger_type(
                         jstr(e, "triggerType", "")) & 0xF)) |
                    (((unsigned)(sh1x_activation_type(
                         jstr(e, "activationType", "")) & 0xF)) << 4);
            o->mapPointIdx = (unsigned char)(jint(e, "mapPointIdx", 0) & 0xFF);
            /* requiredItemId — the e_InvItemId member names (the observed
             * map-event domain is ALL names, no plain ints) resolve through
             * the verbatim table; a plain int stays verbatim */
            {
                const char *ri = jstr(e, "requiredItemId", NULL);
                o->requiredItemId = (unsigned char)(ri ? sh1x_inv_item_id(ri)
                                                      : (jint(e, "requiredItemId", 0) & 0xFF));
            }
            int sysState = sh1x_sys_state(jstr(e, "sysState", ""));
            int eventParam = jint(e, "eventParam", 0) & 0xFF;
            /* transitionFlags — e_AreaTransitionFlags members (map.h:160-
             * 166), OR-combinations included (`A | B` splits on '|'), a
             * plain int stays verbatim */
            int tflags = jint(e, "transitionFlags", -1);
            if (tflags < 0) {
                char buf[96];
                tflags = 0;
                snprintf(buf, sizeof(buf), "%s",
                         jstr(e, "transitionFlags", ""));
                char *b = buf;               /* hand-rolled split (no
                                              * strtok_r: the mingw twin's
                                              * strict-ansi string.h gates
                                              * it) */
                for (;;) {
                    char *bar = strchr(b, '|');
                    if (bar) *bar = '\0';
                    tflags |= sh1x_transition_flags(b);
                    if (!bar) break;
                    b = bar + 1;
                }
            }
            /* sfxPairIdx — e_SfxPairIdx members are plain numeric names
             * (SfxPairIdx_1 == 1, sfx.h:16-43); a plain int stays
             * verbatim */
            {
                const char *sf = jstr(e, "sfxPairIdx", NULL);
                int sfxPair = (sf && !strncmp(sf, "SfxPairIdx_", 11))
                                  ? atoi(sf + 11)
                                  : jint(e, "sfxPairIdx", 0);
                /* the packed @8 bitfield write below */
                sfxPairLocal = sfxPair & 0x1F;
            }
            int rail = jintb(e, "setCameraRail", 0) ? 1 : 0;
            int mapIdx = sh1x_map_idx(jstr(e, "mapIdx", "MapIdx_MAP0_S00"));
            o->w8 = ((unsigned)(sysState & 0x1F)) |
                    (((unsigned)(eventParam & 0xFF)) << 5) |
                    (((unsigned)(tflags & 0x3F)) << 13) |
                    (((unsigned)(sfxPairLocal & 0x1F)) << 19) |
                    (((unsigned)rail) << 24) |
                    (((unsigned)(mapIdx & 0x3F)) << 25);
            /* the DERIVED eventFunc: mapEventFuncs[eventParam] for
             * SysState_EventCallback only (game_sys_states.c:806-813) */
            snprintf(o->eventFunc, sizeof(o->eventFunc), "%s",
                     (sysState == 10 && eventParam < md->nEventFuncs)
                         ? md->eventFuncs[eventParam] : "");
        }
    }

    /* charaGroupIds — g_MapOverlayHdr.charaGroupIds[CHARA_GROUP_COUNT=4]
     * (map.h:552, chara.h:16) */
    {
        const JValue *gs = jarr(m, "charaGroupIds");
        int n = jcount(gs);
        for (int k = 0; k < n && k < SH1X_MAX_CHARA_GROUPS; k++) {
            const JValue *g = jat(gs, k);
            snprintf(md->groupIds[md->nGroupIds++], sizeof(md->groupIds[0]),
                     "%s", (g && g->type == JV_STR) ? g->str : "");
        }
    }

    /* charaSpawns — s_SpawnInfo (map.h:417-426), the [2][16] flattening
     * the GLB carries. charaIdEffective is resolved HERE (npc_main.c:
     * 131-139: charaId, else charaGroupIds[row] for Chara_None — row =
     * i / 16), not read from the GLB's derived field. */
    {
        const JValue *ss = jarr(m, "charaSpawns");
        int n = jcount(ss);
        for (int k = 0; k < n && md->nSpawns < SH1X_MAX_CHARA_SPAWNS; k++) {
            const JValue *s = jat(ss, k);
            if (!s) continue;
            Sh1xCharaSpawn *o = &md->spawns[md->nSpawns++];
            o->group = jint(s, "group", 0);
            o->slot = jint(s, "idx", 0);
            o->x = sh1x_q12f(jnum(s, "positionX", 0.0));
            o->z = sh1x_q12f(jnum(s, "positionZ", 0.0));
            int cid = sh1x_chara_id(jstr(s, "charaId", "Chara_None"));
            o->charaId = (signed char)(cid < 0 ? 0 : cid);
            /* the stored q0_8 byte: the GLB's rotationYQ8 IS the packed
             * Q8_ANGLE(deg) (fixed_point.h:455-463 CLAMP(TO_FIXED(deg/
             * 360, 8), 0, 255)); fall back to repacking the degrees */
            int q8 = jint(s, "rotationYQ8", -1);
            if (q8 < 0 || q8 > 255) {
                double deg = jnum(s, "rotationY", 0.0);
                q8 = (int)(deg / 360.0 * 256.0);
                if (q8 < 0) q8 = 0;
                if (q8 > 255) q8 = 255;
            }
            o->rotY = (unsigned char)q8;
            o->flags = (signed char)jint(s, "flags", 0);
            o->diffMin = (signed char)sh1x_game_difficulty(
                jstr(s, "gameDifficultyMin", "GameDifficulty_Normal"));
            if (o->charaId > 0) {
                o->charaIdEffective = o->charaId;
            } else {
                /* W89-e: the group index guard must reject NEGATIVES too —
                 * a hostile GLB's charaSpawns[].group of -1 passed the old
                 * `group < SH1X_MAX_CHARA_GROUPS` test and read
                 * groupIds[-1] (an OOB read INSIDE Sh1xMapData — garbage
                 * chars, then sh1x_chara_id's -1 -> 0; the W72 hostile-GLB
                 * guard class). The ripper only emits 0/1 (the [2][16]
                 * charaSpawnInfos flattening), so no real file changes. */
                const char *g = md->groupIds[(o->group >= 0 &&
                                              o->group < SH1X_MAX_CHARA_GROUPS)
                                                 ? o->group : 0];
                int gid = sh1x_chara_id(g);
                o->charaIdEffective = (signed char)(gid < 0 ? 0 : gid);
            }
        }
    }
}

/* ==================================================================== */
/* (a cont.) THE RUNTIME QUERIES — the two decomp lookups, ported        */
/* ==================================================================== */

/* Collision_NearbyTriggersGet (collision.c:44-81, 0x80069860) — the
 * per-frame collect of every trigger whose AABB expanded by the
 * Q12(16.0) AABB_BUFFER contains the position. Port verbatim — the walk
 * breaks on isEndOfArray (collision.c:57) like the decomp; our packed
 * table never carries the terminator record (the ripper drops it,
 * gen_map_data.py:242-243), so the count is the bound. out[] receives
 * the trigger indices.
 *
 * THE ONE DEVIATION, documented: the decomp's walk is UNBOUNDED —
 * collision.c:75-78 stores at [collisionTriggerCount] and increments
 * with NO cap, so >20 nearby triggers overflow its own [20] global
 * (trigger.h:50, whose own TODO admits "Guessed size" — a PS1 BSS
 * overflow quirk whose victim depends on the link order). This port
 * stops the walk at outMax (the first-outMax in table order) — the
 * only memory-safe reading; corpus census max nearby = 12, so no
 * shipped file ever reaches the seam. */
static int sh1x_collision_triggers_nearby(const Sh1xMapData *md,
                                           int posX, int posZ, /* q19_12 */
                                           int out[], int outMax) {
    enum { AABB_BUFFER = 16 << 12 };
    int nOut = 0;
    for (int i = 0; i < md->nCollTriggers && nOut < outMax; i++) {
        unsigned raw = md->collTriggers[i].raw;
        if (sh1x_ct_end(raw)) break;   /* the isEndOfArray walk stop */
        /* W138-D: positionX/Z are s32:10 (trigger.h:38-39) and can be
         * negative; the old `<< 12` is UB in C for a negative left
         * operand (the W87-D class, missed on this overlay path). The
         * decomp's FP_TO is a MIPS sll (defined); `* 4096` is the same
         * value on every two's-complement host and defined in C99. */
        int minX = sh1x_ct_x(raw) * 4096;
        int maxX = (sh1x_ct_x(raw) + sh1x_ct_size_x(raw)) * 4096;
        int minZ = sh1x_ct_z(raw) * 4096;
        int maxZ = (sh1x_ct_z(raw) + sh1x_ct_size_z(raw)) * 4096;
        minX -= AABB_BUFFER; maxX += AABB_BUFFER;
        minZ -= AABB_BUFFER; maxZ += AABB_BUFFER;
        if (posX >= minX && maxX >= posX && posZ >= minZ && maxZ >= posZ)
            out[nOut++] = i;
    }
    return nOut;
}

/* Map_SpeedZoneTypeGet (draw.c:146-175, 0x8003BF60) — zoneType starts
 * Slow (0) and the HIGHEST-type zone containing the position wins
 * (draw.c:163-167 `zoneType < curZone->type`). The MAP0_S00 hardcoded
 * Normal branch (draw.c:153-156) keys on the savegame mapIdx — the
 * CURRENT OVERLAY — which the PoC's room-scoped mapData knows by name
 * (md->overlay, the ripper's injected key, ipd2gltf.py _room_mapdata):
 * the branch is ported VERBATIM (return Normal before the table walk).
 * The intro alley's own table (SPEED_ZONES_THR, map_info.c:403-406:
 * three zones — Fast over x[-320,280] z[-240,200], Fast over the
 * z[200,240] bridge strip, Normal over x[-280,-80] z[200,400]) DOES
 * cover the alley proper (the alley spawn at (-29.5, 128.7) sits
 * inside the first Fast zone) — without the hardcoded branch the
 * table-only verdict there is Fast, NOT the engine's Normal, so the
 * branch is load-bearing for the alley, not cosmetic.) */
static int sh1x_speed_zone_type_get(const Sh1xMapData *md,
                                    float posX, float posZ) {
    int zoneType = 0; /* SpeedZoneType_Slow */
    /* draw.c:153-156: `if (g_SavegamePtr->mapIdx == MapIdx_MAP0_S00)
     * return SpeedZoneType_Normal;` — the savegame mapIdx is the current
     * overlay; the render engine's room-scoped stand-in is md->overlay */
    if (!strcmp(md->overlay, "MAP0_S00")) {
        return 1; /* SpeedZoneType_Normal (e_SpeedZoneType map.h:132-137) */
    }
    for (int i = 0; i < md->nSpeedZones; i++) {
        const Sh1xSpeedZone *z = &md->speedZones[i];
        /* the decomp compares q19_12 vs Q4_TO_Q12 (v<<8) — the q11_4
         * raws here are the same values <<12 vs <<12 */
        if (posX >= (float)z->minX / 16.0f && (float)z->maxX / 16.0f >= posX &&
            posZ >= (float)z->minZ / 16.0f && (float)z->maxZ / 16.0f >= posZ &&
            zoneType < z->type)
            zoneType = z->type;
    }
    return zoneType;
}
/* GET_MOVE_SPEED (player_control.c:4603-4605) — the run caps */
static float sh1x_speed_zone_run_mps(int zoneType) {
    return zoneType == 2 ? 5.0f : zoneType == 0 ? 3.5f : 4.0f;
}

/* ==================================================================== */
/* (c) THE CHARA SPAWN EXEC — Game_NpcRoomInitSpawn's slot derivation    */
/* (npc_main.c:58-161, 0x80037F24), engine-fresh                         */
/* ==================================================================== */
static void sh1x_mapdata_spawn_exec(Sh1x *sx) {
    Sh1xMapData *md = &sx->mapData;
    md->nSpawnInst = 0;
    if (!md->hasMapData) return;
    for (int i = 0; i < md->nSpawns && i < 32; i++) {
        const Sh1xCharaSpawn *cs = &md->spawns[i];
        /* the unused-slot skip (npc_main.c:102: flags ==
         * CharaSpawnFlag_None) */
        if (cs->flags == 0) continue;
        /* npc_main.c:108 (gameDifficulty < gameDifficultyMin) and
         * :113-120 (the active-chunk proximity + the 22 m/20 m player
         * distance, Math_Distance2dCheck npc_main.c:473-506) are
         * gameplay-only gates — a render engine has no savegame/player
         * position, so every live slot places its actor (engine-fresh).
         * ALSO omitted, same reason (no savegame / no NPC array / no
         * VBlank budget in a render engine): the g_VBlanks < 4 walk
         * budget (:91), the cutscene npcFlags break (:93-96), the
         * savegame visit/death gates — SysFlag_NoEnemySpawn,
         * !HAS_FLAG(mapEnemyStates, i), HAS_FLAG(field_228C, i)
         * (:99-101) — and the free-NPC-slot search (:122-125); only
         * the flags == CharaSpawnFlag_None skip (:102) is ported. */
        Sh1xSpawnInst *si = &md->spawnInst[md->nSpawnInst++];
        si->taken = 1;
        si->slot = cs->group * 16 + cs->slot;   /* attackingNpcIdx
                                       * (npc_main.c:142) — the LINEAR index
                                       * over the full charaSpawnInfos[2][16]
                                       * table (curCharaSpawn = &[0][0] :74,
                                       * the i++ walk :91; 16 = the row width,
                                       * map.h:553), the savegame
                                       * mapEnemyStates bit (npc_main.c:100) */
        si->charaId = cs->charaIdEffective;  /* :131-139 (resolved at
                                       * parse, the group fallback) */
        si->stateStep = cs->flags;    /* model.stateStep (npc_main.c:
                                       * 143-144, controlState = 0) */
        si->x = (float)cs->x / 4096.0f;   /* position.vx (npc_main.c:147) */
        si->z = (float)cs->z / 4096.0f;   /* position.vz (npc_main.c:148) */
        /* position.vy = the Collision_SurfaceGet floor (:149-150) — the
         * render engine has no IPD collision surface; the overlay draws
         * the marker on its debug floor plane instead */
        si->rotDeg = (float)cs->rotY * 360.0f / 256.0f;  /* Q8_TO_Q12
                                       * (npc_main.c:151), deg form */
    }
}

/* ==================================================================== */
/* (b) THE --map-data-debug OVERLAY                                      */
/*                                                                      */
/* Draws at the decomp world positions mapped to the GLB frame          */
/* (glTF = (X, y, -Z)): (i) the collision-trigger AABBs (the           */
/* [positionX, positionX+sizeX] x [positionZ, positionZ+sizeZ] rects of  */
/* trigger.c:113-116), (ii) the speed-zone rects color-coded by the run  */
/* cap, (iii) the map points + the EVENT trigger shapes the engine       */
/* derives (the TouchAabb 0.25 m-unit half-extent rects, the TouchObb    */
/* one-sided 4 m approach slabs, the TouchObbFacing door-line boxes,    */
/* the TouchFacing 0.8 m circles), (iv) the spawned actor markers with   */
/* their headings, + the legend and the Map_SpeedZoneTypeGet result at   */
/* the camera watch point (the chase-camera speed hint).                 */
/*                                                                      */
/* The debug floor plane: the rects are XZ data; they draw at the MAIN */
/* room's own bmin.y + 0.12 m (g_mapdataPlaneY, captured before the     */
/* mapLink neighbor merge — the decomp data carries no Y; a debug plane */
/* choice).                                                             */
/* ==================================================================== */
static int g_mapdataDebug = 0;   /* --map-data-debug (sh1_main.c) */
float g_mapdataPlaneY = -1e30f; /* the main room's own floor: set in
                                 * sh1_main.c right after scene_load_glb
                                 * (pre-neighbor-merge) */

/* world (GLB frame) -> fb pixel; 0 when behind the camera (the same
 * projection as the snow flake path — sh_wspr_project, sh1_water.c:731-752) */
static int sh1x_md_project(const mat4 *vp, float wx, float wy, float wz,
                           const Frame *fb, float *sx, float *sy) {
    float cx = vp->m[0] * wx + vp->m[4] * wy + vp->m[8] * wz + vp->m[12];
    float cy = vp->m[1] * wx + vp->m[5] * wy + vp->m[9] * wz + vp->m[13];
    float cw = vp->m[3] * wx + vp->m[7] * wy + vp->m[11] * wz + vp->m[15];
    if (cw <= 1e-6f) return 0;
    float ndcX = cx / cw, ndcY = cy / cw;
    *sx = (ndcX + 1.0f) * 0.5f * (float)fb->w;
    *sy = (1.0f - (ndcY + 1.0f) * 0.5f) * (float)fb->h;
    return 1;
}

/* Bresenham line, Liang-Barsky-clipped against an fb-sized window (the
 * zone rects are whole-town scale — an unclipped walk would step 1e5+
 * off-screen pixels per edge) */
static void sh1x_md_line(Frame *fb, float x0f, float y0f, float x1f,
                         float y1f, unsigned r, unsigned g, unsigned b) {
    int x0 = (int)x0f, y0 = (int)y0f, x1 = (int)x1f, y1 = (int)y1f;
    const int W = fb->w, H = fb->h;
    /* clip window: the fb + a 2px apron (the integer Bresenham clips
     * exactly at the window; the apron keeps the 2x2 marker dots whole) */
    const int xmin = -2, xmax = W + 2, ymin = -2, ymax = H + 2;
    int dx = x1 - x0, dy = y1 - y0;
    /* V45 I1-F1: t0/t1 must stay FLOAT — the Liang-Barsky boundary
     * crossings tk are fractional in (0,1); the old int t0/t1 truncated
     * every tk to 0, so an END clip collapsed the line to its start
     * pixel (t1=0 -> x1=x0) and a START trim never advanced (t0=0).
     * Probe: (100,100)->(5000,100) in a 320x224 fb drew 1 px instead
     * of ~220. Affects the --map-data-debug overlay's whole-town
     * rect/poly outlines (the off-screen-exiting edges).
     * W92-c remediation (the PR's own version hung): after the END
     * clip dx,dy MUST be recomputed — the Bresenham walk below derives
     * its error pattern from dx,dy and terminates on reaching (x1,y1);
     * a pattern derived from the FULL original span can miss an
     * int-truncated clipped endpoint by 1px and then walk forever
     * (verified: fog_poc --map-data-debug on SU0203 rc=124 hang). */
    float t0 = 0.0f, t1 = 1.0f;
    int p[4] = { -dx, dx, -dy, dy };
    int q[4] = { x0 - xmin, xmax - x0, y0 - ymin, ymax - y0 };
    for (int k = 0; k < 4; k++) {
        if (p[k] == 0) {
            if (q[k] < 0) return;         /* parallel + outside */
        } else {
            float tk = (float)q[k] / (float)p[k];
            if (p[k] < 0) { if (tk > t1) return; if (tk > t0) t0 = tk; }
            else          { if (tk < t0) return; if (tk < t1) t1 = tk; }
        }
    }
    /* W92-c remediation, order-independent form (the PR's own version
     * hung, and the naive dx-recompute-inside-each-clip breaks the
     * BOTH-clips case: the t0 advance would use the t1-recomputed span).
     * Derive BOTH clipped endpoints from the ORIGINAL x0,y0,dx,dy, then
     * recompute the walk span once — the Bresenham below terminates on
     * reaching (x1,y1) exactly, so the error pattern must come from the
     * CLIPPED dx,dy (a full-span pattern can miss an int-truncated
     * clipped endpoint by 1px and walk forever: verified hang,
     * fog_poc --map-data-debug on SU0203). */
    if (t0 > 0.0f || t1 < 1.0f) {
        int nx0 = x0 + (int)((float)dx * t0);
        int ny0 = y0 + (int)((float)dy * t0);
        int nx1 = x0 + (int)((float)dx * t1);
        int ny1 = y0 + (int)((float)dy * t1);
        x0 = nx0; y0 = ny0; x1 = nx1; y1 = ny1;
        dx = x1 - x0; dy = y1 - y0;
    }
    if (x0 == x1 && y0 == y1) {   /* clipped to a point: 1 px + done */
        if (x0 >= 0 && x0 < W && y0 >= 0 && y0 < H) {
            uint8_t *p2 = fb->rgb + ((size_t)y0 * W + x0) * 3;
            p2[0] = (uint8_t)r; p2[1] = (uint8_t)g; p2[2] = (uint8_t)b;
        }
        return;
    }
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
    int err = adx - ady;
    for (;;) {
        if (x0 >= 0 && x0 < W && y0 >= 0 && y0 < H) {
            uint8_t *p2 = fb->rgb + ((size_t)y0 * W + x0) * 3;
            p2[0] = (uint8_t)r; p2[1] = (uint8_t)g; p2[2] = (uint8_t)b;
        }
        if (x0 == x1 && y0 == y1) break;
        /* W138-D: `err << 1` on the negative adx-ady is UB (the W87-D
         * class); `* 2` is the same value and defined in C99.          */
        int e2 = err * 2;
        if (e2 > -ady) { err -= ady; x0 += sx; }
        if (e2 < adx)  { err += adx; y0 += sy; }
    }
}

static void sh1x_md_dot(Frame *fb, int x, int y, unsigned r, unsigned g,
                        unsigned b) {
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int px = x + dx, py = y + dy;
            if (px < 0 || px >= fb->w || py < 0 || py >= fb->h) continue;
            if (dx && dy) continue;  /* + shaped marker: center + arms */
            uint8_t *p = fb->rgb + ((size_t)py * fb->w + px) * 3;
            p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
        }
}

/* one world-space decomp XZ rect (meters) -> the fb outline. Corners in
 * DECOMP space; the (x,-z) map to GLB happens inside. */
static void sh1x_md_rect(Frame *fb, const mat4 *vp, float y,
                         float x0, float z0, float x1, float z1,
                         unsigned r, unsigned g, unsigned b) {
    float px[4], py[4];
    float cx[4] = { x0, x1, x1, x0 }, cz[4] = { z0, z0, z1, z1 };
    for (int k = 0; k < 4; k++)
        if (!sh1x_md_project(vp, cx[k], y, -cz[k], fb, &px[k], &py[k]))
            return;   /* any corner behind: skip (a debug overlay, no
                       * near-plane clipping — the decomp has none either,
                       * the OT bucket cull drops the quad) */
    for (int k = 0; k < 4; k++) {
        int n = (k + 1) & 3;
        sh1x_md_line(fb, px[k], py[k], px[n], py[n], r, g, b);
    }
}

/* one world-space decomp XZ polygon (n corners) -> the fb outline */
static void sh1x_md_poly(Frame *fb, const mat4 *vp, float y,
                        const float *xs, const float *zs, int n,
                        unsigned r, unsigned g, unsigned b) {
    float px[16], py[16];
    if (n < 3 || n > 16) return;
    for (int k = 0; k < n; k++)
        if (!sh1x_md_project(vp, xs[k], y, -zs[k], fb, &px[k], &py[k]))
            return;
    for (int k = 0; k < n; k++) {
        int m = (k + 1) % n;
        sh1x_md_line(fb, px[k], py[k], px[m], py[m], r, g, b);
    }
}

static const char *SH1X_SPEED_ZONE_NAMES[3] = { "Slow", "Normal", "Fast" };

/* the per-shape walkable floors, once per scene on the first overlay
 * draw (the decomp anchors map data on the walkable surface: every
 * spawn sits on Collision_SurfaceGet's floor npc_main.c:149-150, the
 * touch events fire at the player's walkable position; the render
 * mesh's up-facing opaque surface is the proxy — snow_gnd_at,
 * sh1_snow.c:287, the same probe the snow ground datum uses).
 * The band is bmin.y-1 .. bmin.y+10 (the HIGHEST walkable surface in
 * it — a bridge wins over the pit below); a far-town shape (outside
 * the scene bounds + 40 m) or a NOHIT skips the probe and keeps the
 * flat debug plane. */
static void sh1x_md_shape_floors(Sh1xMapData *md, const Scene *sc,
                                 float flatPlane) {
    if (md->floors.floorsDone) return;
    md->floors.floorsDone = 1;
    const float lo = sc->bounds.bmin.y - 1.0f, hi = sc->bounds.bmin.y + 10.0f;
    const float bx = sc->bounds.bmin.x - 40.0f, bX = sc->bounds.bmax.x + 40.0f;
    const float bz = sc->bounds.bmin.z - 40.0f, bZ = sc->bounds.bmax.z + 40.0f;
    for (int k = 0; k < md->nPoints; k++) {
        md->floors.ptFloor[k] = flatPlane;
        float x = (float)md->points[k].x / 4096.0f;
        float z = -((float)md->points[k].z / 4096.0f);   /* -> glTF */
        if (x < bx || x > bX || z < bz || z > bZ) continue;
        float g = snow_gnd_at(sc, x, z, lo, hi);
        if (g != SNOW_GND_NOHIT) md->floors.ptFloor[k] = g + 0.02f;
    }
    for (int i = 0; i < md->nCollTriggers; i++) {
        unsigned raw = md->collTriggers[i].raw;
        md->floors.ctFloor[i] = flatPlane;
        float x = (float)sh1x_ct_x(raw) + sh1x_ct_size_x(raw) * 0.5f;
        float z = -((float)sh1x_ct_z(raw) + sh1x_ct_size_z(raw) * 0.5f);
        if (x < bx || x > bX || z < bz || z > bZ) continue;
        float g = snow_gnd_at(sc, x, z, lo, hi);
        if (g != SNOW_GND_NOHIT) md->floors.ctFloor[i] = g + 0.02f;
    }
    for (int k = 0; k < md->nSpawnInst; k++) {
        md->floors.siFloor[k] = flatPlane;
        float x = md->spawnInst[k].x, z = -md->spawnInst[k].z;
        if (x < bx || x > bX || z < bz || z > bZ) continue;
        float g = snow_gnd_at(sc, x, z, lo, hi);
        if (g != SNOW_GND_NOHIT) md->floors.siFloor[k] = g + 0.02f;
    }
}

/* W84 (--door-rail): the walkable floor under a glTF (x,z) in metres — the
 * same probe as the floors above (the render mesh's up-facing surface in
 * the bmin.y-1 .. +10 band, the highest walkable surface wins), the flat
 * plane (the main room's own lowest geometry, g_mapdataPlaneY) when the
 * point is off-mesh / a NOHIT. This stands in for Collision_SurfaceGet's
 * floorHeight at the destination map point: Game_PlayerHeightUpdate
 * (player_pos_update.c:45-56) sets Harry's feet on it after the room load,
 * and the through-door rail start is that feet height - 1.95
 * (vcSetTHROUGH_DOOR_CAM_PARAM_in_VC_WORK, vc_main.c:849).                   */
/* W188: THE SPAWN-FLOOR PROBE SEAM -- sh1_anm.c's Chara_Spawn twin needs
 * Collision_SurfaceGet's floorHeight at the spawn (spawn.c:112-113) but
 * holds no Scene pointer; the boot registers its scene right where
 * g_mapdataPlaneY is captured (the pre-merge main room). The engine-
 * frame wrapper takes the ENGINE (x, y-down, z) and returns the ENGINE
 * floor height (GLB y-up negated: the same -Y hand-off the DMS/TRS
 * frame uses). */
static const Scene *g_floorProbeScene;
static float sh1x_mapdata_floor_at(const Scene *sc, float x, float z);
void sh1x_floor_probe_scene_set(const Scene *sc) { g_floorProbeScene = sc; }
float sh1x_floor_at_engine(float x, float zEngine) {
    if (!g_floorProbeScene) return -g_mapdataPlaneY;
    /* GLB frame = (x, y-up, -zEngine); the engine floor = -GLB floor */
    return -sh1x_mapdata_floor_at(g_floorProbeScene, x, -zEngine);
}

float sh1x_mapdata_floor_at(const Scene *sc, float x, float z) {
    const float flat = (g_mapdataPlaneY > -1e29f) ? g_mapdataPlaneY : sc->bounds.bmin.y;
    const float lo = sc->bounds.bmin.y - 1.0f, hi = sc->bounds.bmin.y + 10.0f;
    const float bx = sc->bounds.bmin.x - 40.0f, bX = sc->bounds.bmax.x + 40.0f;
    const float bz = sc->bounds.bmin.z - 40.0f, bZ = sc->bounds.bmax.z + 40.0f;
    if (x < bx || x > bX || z < bz || z > bZ) return flat;
    float g = snow_gnd_at(sc, x, z, lo, hi);
    return (g != SNOW_GND_NOHIT) ? g : flat;
}

static void sh1_mapdata_debug_draw(Frame *fb, const Renderer *R,
                                   const CamPose *cam, const mat4 *vp) {
    if (!g_mapdataDebug) return;
    const Sh1x *sx = &R->sc->sh1x;
    const Sh1xMapData *md = &sx->mapData;
    if (!md->hasMapData) {
        hud_text(fb, 12, 9, "MAPDATA: none in this GLB (pre-W76 GLB?)",
                 255, 96, 96);
        return;
    }
    /* the debug floor plane. The rects are XZ data; they draw a hair
     * above the MAIN ROOM's lowest geometry (g_mapdataPlaneY — captured
     * at load, BEFORE the mapLink neighbor merge extends the scene
     * bounds: a merged neighbor at another level, e.g. ER00FE's -5 m
     * basement next to ER01FE's 0.1 m hallway, would sink the whole
     * overlay under the room; the decomp data carries no Y — a debug
     * plane choice) */
    const float y = ((g_mapdataPlaneY > -1e29f) ? g_mapdataPlaneY
                                                : R->sc->bounds.bmin.y) +
                    0.12f;

    /* the camera WATCH point (the player-position analog in a render
     * engine — what the camera looks at, 2 m ahead; CamPose.forward is
     * the unit look direction) — the decomp XZ: glTF x, -glTF z */
    v3 fwd = cam->forward;
    float wx = cam->pos.x + fwd.x * 2.0f;
    float wz = -(cam->pos.z + fwd.z * 2.0f);

    /* the ACTIVE trigger set at the watch point — the verbatim
     * Collision_NearbyTriggersGet port (the ±16 m AABB_BUFFER collect,
     * collision.c:44-81), the engine's own per-frame player query
     * (World_NearbyPlayerCollisionTriggersGet, collision_trigger.c:23-26)
     * evaluated at the camera target instead */
    int nearby[20];   /* s_ActiveCollisionTriggers.collisionTriggers[20],
                       * trigger.h:50 */
    int nNearby = sh1x_collision_triggers_nearby(
        md, (int)(wx * 4096.0f), (int)(wz * 4096.0f), nearby, 20);

    /* the per-shape walkable floors (one pass, then cached) + the FLAT
     * plane for the whole-town speed-zone rects (they span hundreds of
     * meters — the flat plane reads them as the run-hint layer) */
    sh1x_md_shape_floors((Sh1xMapData *)md, R->sc, y);

    /* ---- (ii) the speed zones — the chase-camera speed hints -------- */
    for (int i = 0; i < md->nSpeedZones; i++) {
        const Sh1xSpeedZone *z = &md->speedZones[i];
        unsigned col[3] = { 80, 160, 255 };              /* Slow  blue */
        if (z->type == 1) { col[0] = 90; col[1] = 220; col[2] = 90; }  /* N */
        if (z->type == 2) { col[0] = 255; col[1] = 170; col[2] = 60; } /* F */
        sh1x_md_rect(fb, vp, y, (float)z->minX / 16.0f,
                     (float)z->minZ / 16.0f, (float)z->maxX / 16.0f,
                     (float)z->maxZ / 16.0f, col[0], col[1], col[2]);
    }

    /* ---- (i) the collision trigger rects ---------------------------- */
    for (int i = 0; i < md->nCollTriggers; i++) {
        unsigned raw = md->collTriggers[i].raw;
        int x = sh1x_ct_x(raw), z = sh1x_ct_z(raw);
        /* the decoded TRIGGER_HEIGHT_GET ceiling (trigger.c:21-22:
         * -(steps/2 + 1.5) m) colors the class: the tall ledges (steps
         * 4+ decode to <= -3.5 m — the step-up family) magenta, the
         * sidewalk/step family (steps 1-3 -> -2.0..-3.0 m) cyan; the
         * ACTIVE (nearby-collected) triggers draw bright */
        unsigned r = 0, g = 200, b = 220;
        if (sh1x_ct_ceiling_m(raw) <= -3.5f) { r = 255; g = 90; b = 255; }
        int active = 0;
        for (int k = 0; k < nNearby; k++)
            if (nearby[k] == i) { active = 1; break; }
        if (active) { g = 255; b = 255; }
        sh1x_md_rect(fb, vp, md->floors.ctFloor[i], (float)x, (float)z,
                     (float)(x + sh1x_ct_size_x(raw)),
                     (float)(z + sh1x_ct_size_z(raw)), r, g, b);
    }

    /* ---- (iii) the map points + the event trigger shapes ------------- */
    for (int k = 0; k < md->nPoints; k++) {
        const Sh1xMapPoint *p = &md->points[k];
        float px, py;
        if (!sh1x_md_project(vp, (float)p->x / 4096.0f, md->floors.ptFloor[k],
                             -((float)p->z / 4096.0f), fb, &px, &py))
            continue;
        sh1x_md_dot(fb, (int)px, (int)py, 255, 255, 0);
    }
    for (int k = 0; k < md->nEvents; k++) {
        const Sh1xMapEvent *e = &md->events[k];
        int tt = (int)(e->f4 & 0xF);
        if (tt <= 0 || tt > 4) continue;    /* Tick/EndOfArray: no shape */
        if (e->mapPointIdx >= md->nPoints) continue;
        const Sh1xMapPoint *p = &md->points[e->mapPointIdx];
        float yk = md->floors.ptFloor[e->mapPointIdx];   /* the point's
                                    * own floor — the trigger anchors
                                    * there in the engine (the player
                                    * walks the same surface) */
        float x = (float)p->x / 4096.0f, z = (float)p->z / 4096.0f;
        int pr0 = (int)((p->packed4 >> 16) & 0xFF);   /* triggerParam0 */
        int pr1 = (int)((p->packed4 >> 24) & 0xFF);   /* triggerParam1 */
        if (tt == 1) {
            /* TouchAabb (events_main.c:119-134): the half-extents are
             * triggerParam0/1 * Q12(0.25) meters */
            sh1x_md_rect(fb, vp, yk, x - pr0 * 0.25f, z - pr1 * 0.25f,
                         x + pr0 * 0.25f, z + pr1 * 0.25f, 0, 255, 128);
        } else if (tt == 2) {
            /* TouchFacing (events_main.c:215-265): the 0.8 m radius
             * circle around the point (the facing cone is player state).
             * The engine measures from a point 1/8 m BEHIND the player
             * along their heading (position - (sin,cos)/8, the DIV_FAST
             * /8 reference offset, events_main.c:229-230) — a player-
             * position shift, not part of the cone; the overlay draws
             * the anchor disc at the map point */
            float cx[12], cz[12];
            for (int v = 0; v < 12; v++) {
                float a = (float)v * (360.0f / 12.0f);
                cx[v] = x + 0.8f * cosf(a * 3.14159265f / 180.0f);
                cz[v] = z + 0.8f * sinf(a * 3.14159265f / 180.0f);
            }
            sh1x_md_poly(fb, vp, yk, cx, cz, 12, 0, 200, 120);
        } else {
            /* the OBB family. Local frame: the two DISTINCT engine
             * angle conversions — TouchObbFacing uses Q12_ANGLE_FROM_Q8
             * (+(triggerParam0 << 4), events_main.c:284/:309, the
             * non-negated form) while Event_CollideObbCheck uses its own
             * odd negated form (-(param0 << 20) >> 16, :374 — the decomp's
             * own TODO: "Q12_ANGLE_FROM_Q8 doesn't match here"); the
             * overlay's boxes use only |cos|/|sin| so the drawn geometry
             * is identical either way); the box's v half-extent =
             * triggerParam1/16 m. */
            float ang = -((float)pr0 * 16.0f) * (3.14159265f * 2.0f / 4096.0f);
            float s = sinf(ang), c = cosf(ang);
            float len = (float)pr1 / 16.0f;
            if (tt == 3) {
                /* TouchObbFacing (events_main.c:267-344): the door-line
                 * box — the world-axis half-extents |cos|*len (X) and
                 * |sin|*len (Z) (scaledCosRotY/scaledSinPlayerRotY /16,
                 * :283-284/:309-310); enforce a 0.06 m minimum so the
                 * degenerate door LINE still draws as a thin slab (the
                 * player's own 0.5 m box thickens it in the engine SAT) */
                float hx = fabsf(c) * len, hz = fabsf(s) * len;
                if (hx < 0.06f) hx = 0.06f;
                if (hz < 0.06f) hz = 0.06f;
                sh1x_md_rect(fb, vp, yk, x - hx, z - hz, x + hx, z + hz,
                             255, 200, 0);
            } else {
                /* TouchObb (events_main.c:346-393): the trigger region is
                 * the ONE-SIDED slab |v| <= len across the door, u <=
                 * Q12(4.0) along the approach (:377-378 `temp > Q12(4.0f)`
                 * rejects only u > 4), INTERSECTED with the world-axis
                 * rough-rejection box |dx| <= param1/8 m and |dz| <=
                 * param1/8 m (:361-368 — `param1 << 9 < ABS(deltaX)` and
                 * `shift8Field_7 * 2 < ABS(deltaZ)`, both thresholds
                 * param1*512 q12 = param1/8 m = 2*len): the -u tail is
                 * BOUNDED by the pre-clip (param1 = 16 -> 2 m), never
                 * unbounded. The corner map [u;v] = [[-s,c],[c,s]]*[dx;dz]
                 * (its own inverse): u = -s*dx + c*dz, v = c*dx + s*dz.
                 * The drawn quad = the EXACT intersection: the world box
                 * clipped by the three half-planes u <= 4, |v| <= len (a
                 * Sutherland-Hodgman pass per plane — the center (u,v) =
                 * (0,0) is always inside, so the region is never empty). */
                float P = (float)pr1 / 8.0f;  /* the pre-clip half-extent */
                float px[8], pz[8]; int np = 4;
                const float bx[4] = { -P, P, P, -P }, bz[4] = { -P, -P, P, P };
                for (int q2 = 0; q2 < 4; q2++) {
                    px[q2] = x + bx[q2]; pz[q2] = z + bz[q2];
                }
                /* the three clip planes (a, b, lim): keep a*dx + b*dz <= lim */
                const float cl[3][3] = {
                    { -s,  c, 4.0f },   /* u <= +4.0 m */
                    {  c,  s, len    }, /* v <= +len   */
                    { -c, -s, len    }, /* -v <= +len  */
                };
                for (int k2 = 0; k2 < 3; k2++) {
                    float nx[8], nz[8]; int nn = 0;
                    for (int q2 = 0; q2 < np; q2++) {
                        int qn = (q2 + 1) % np;
                        float d1 = cl[k2][0] * (px[q2] - x) +
                                  cl[k2][1] * (pz[q2] - z);
                        float d2 = cl[k2][0] * (px[qn] - x) +
                                  cl[k2][1] * (pz[qn] - z);
                        int in1 = d1 <= cl[k2][2], in2 = d2 <= cl[k2][2];
                        if (in1) { nx[nn] = px[q2]; nz[nn] = pz[q2]; nn++; }
                        if (in1 != in2) {
                            float t = (cl[k2][2] - d1) / (d2 - d1);
                            nx[nn] = px[q2] + (px[qn] - px[q2]) * t;
                            nz[nn] = pz[q2] + (pz[qn] - pz[q2]) * t;
                            nn++;
                        }
                    }
                    for (int q2 = 0; q2 < nn; q2++) {
                        px[q2] = nx[q2]; pz[q2] = nz[q2];
                    }
                    np = nn;
                    if (np == 0) break;
                }
                if (np >= 3)
                    sh1x_md_poly(fb, vp, yk, px, pz, np, 255, 140, 0);
            }
        }
    }

    /* ---- (iv) the spawned actor instances ---------------------------- */
    int labeled = 0;   /* the name labels: the first 6 IN VIEW (the table
                        * order can park the first instances off-screen —
                        * a district table, not a room table) */
    for (int k = 0; k < md->nSpawnInst; k++) {
        const Sh1xSpawnInst *si = &md->spawnInst[k];
        float px, py;
        if (!sh1x_md_project(vp, si->x, md->floors.siFloor[k], -si->z,
                             fb, &px, &py))
            continue;
        sh1x_md_dot(fb, (int)px, (int)py, 255, 80, 80);
        /* the heading arrow: the decomp rotation.vy (Q8_TO_Q12 of the
         * q0_8) is the ratan2(dx,dz) convention — 0 = +Z, so the facing
         * direction in decomp XZ is (sin a, cos a) */
        float a = si->rotDeg * 3.14159265f / 180.0f;
        float hx = si->x + sinf(a) * 1.2f, hz = si->z + cosf(a) * 1.2f;
        float q2x, q2y;
        if (sh1x_md_project(vp, hx, md->floors.siFloor[k], -hz, fb, &q2x, &q2y))
            sh1x_md_line(fb, px, py, q2x, q2y, 255, 80, 80);
        /* the chara name label (the e_CharaId table, chara.h:67-138) */
        if (labeled < 6) {
            char nm[24];
            snprintf(nm, sizeof(nm), "%s", sh1x_chara_name(si->charaId));
            hud_text(fb, (int)px + 5, (int)py - 4, nm, 255, 130, 130);
            labeled++;
        }
    }

    /* ---- the legend + the chase-camera zone hint --------------------- */
    {
        char line[96];
        snprintf(line, sizeof(line), "MAPDATA %s [%s]  pts %d  ct %d  ev %d",
                 md->overlay, md->mapType, md->nPoints, md->nCollTriggers,
                 md->nEvents);
        hud_text(fb, 12, 9, line, 255, 224, 128);
        int yy = 20;
        int zt = sh1x_speed_zone_type_get(md, wx, wz);
        snprintf(line, sizeof(line),
                 "zone(cam watch): %s  run cap %.1f m/s   ct nearby %d",
                 SH1X_SPEED_ZONE_NAMES[zt], sh1x_speed_zone_run_mps(zt),
                 nNearby);
        hud_text(fb, 12, yy, line, 200, 232, 200); yy += 11;
        snprintf(line, sizeof(line), "spawn inst %d/%d   ct: cyan/magenta  pt: +  spawn: ->",
                 md->nSpawnInst, md->nSpawns);
        hud_text(fb, 12, yy, line, 150, 150, 158);
    }
}

/* ==================================================================== */
/* W115 (Content_Agent_r44_WorldObjects): the WORLDOBJ RUNTIME —         */
/* the ADOO DOOR (the WorldObject_Door consumption, the NURSE2           */
/* cutscene's ADOOR DMS track swinging the room's own DOOR_HID static    */
/* rows) + the collision-trigger / map-event / speed-zone consumption   */
/* (the Event_Update walk + the trigger-flags state machine + the zone   */
/* verdict, all engine-verbatim and logged). The unity-TU carrier:       */
/* this include lands at sh1_mapdata.c's tail — after every component    */
/* the worldobj runtime reads (sh1_dms.c's g_cutPlayer + the DMS         */
/* transform accessor, sh1_scene.c's Sh1xMapData + the sine LUT,         */
/* sh1_lens_flare.c's fx_div_fast/fx_q12_angle, sh1_render.c's          */
/* sh1x_rot_matrix_zxy_neg, sh1_anm.c's g_anmInsts — all visible at      */
/* this position) and before sh1_vcam.c/sh1_main.c. The ONE frame entry  */
/* (sh1_worldobj_frame_tick) is the REPORTED one-line call in            */
/* sh1x_anims_draw_apply (sh1_render.c — right after the propAnim apply  */
/* loop; see the W115 report for the exact line). The Makefile COMPONENTS */
/* list carries the file (the dependency tracking).                      */
/* ==================================================================== */
#include "sh1_worldobj.c"
