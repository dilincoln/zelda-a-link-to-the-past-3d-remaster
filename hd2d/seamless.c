#include <string.h>
#include "hd2d/seamless.h"
#include "hd2d/scene.h"
#include "src/variables.h"
#include "src/zelda_rtl.h"
#include "src/features.h"
#include "src/overworld.h"
#include "src/dungeon.h"
#include "src/load_gfx.h"
#include "src/sprite.h"
#include "src/tagalong.h"
#include "src/nmi.h"
#include "src/assets.h"

bool g_seamless_wanted;

enum { kBlocks = 64 * 64, kWorld = 4096, kMusicFades = 40 };

// The areas Link has just left. As long as he is next to them they stay as he left them.
typedef struct Kept {
  bool on;
  uint8 flags;                // save_ow_event_info when he left
  uint16 blocks[kBlocks];
  uint8 loaded[0x200];        // the sprites that are dead
} Kept;
static Kept g_kept[128];

// All others, unpacked when they are needed.
static struct { bool on; uint8 flags; uint16 blocks[kBlocks]; } g_fresh[128];

static int HeadOf(int s) {  // big areas consist of four
  static const uint8 kHeads[64] = {
     0,  0,  2,  3,  3,  5,  5,  7,   0,  0, 10,  3,  3,  5,  5, 15,
    16, 17, 18, 19, 20, 21, 22, 23,  24, 24, 26, 27, 27, 29, 30, 30,
    24, 24, 34, 27, 27, 37, 30, 30,  40, 41, 42, 43, 44, 45, 46, 47,
    48, 48, 50, 51, 52, 53, 53, 55,  48, 48, 58, 59, 60, 53, 53, 63,
  };
  return kHeads[s & 63];
}
static int SizeOf(int area) { return kOverworldMapIsSmall[area & 0x3f] ? 512 : 1024; }
static int LeftOf(int area) { return (area & 7) * 512; }
static int TopOf(int area) { return (area >> 3 & 7) * 512; }

static bool Outdoors(void) { return !player_is_indoors && overworld_screen_index < 0x80; }

bool Seamless_On(void) {
  return (enhanced_features0 & kFeatures0_SeamlessWorld) && Outdoors() && main_module_index != 11;
}

int Seamless_AreaAt(int x, int y) {
  return x < 0 || y < 0 || x >= kWorld || y >= kWorld ? -1 : HeadOf((y >> 9) << 3 | x >> 9);
}

bool Seamless_Outside(uint16 x, uint16 y) {
  if (!Seamless_On()) return false;
  const int area = overworld_screen_index, size = SizeOf(area);
  return (uint16)(x - LeftOf(area)) >= size || (uint16)(y - TopOf(area)) >= size;
}

const uint16 *Seamless_Map(int area) {
  const int index = area | (overworld_screen_index & 0x40);
  const uint8 flags = save_ow_event_info[index];
  if (g_kept[index].on && g_kept[index].flags == flags) return g_kept[index].blocks;
  if (!g_fresh[index].on || g_fresh[index].flags != flags) {
    static uint8 ram[0x20000];
    memcpy(ram, g_ram, sizeof(ram));
    overworld_screen_index = index, ow_entrance_value = 0;
    if (SizeOf(area) == 1024) Overworld_DecompressAndDrawAllQuadrants();
    else Overworld_DecompressAndDrawOneQuadrant(dung_bg2, index);
    Overworld_HandleOverlaysAndBombDoors();
    memcpy(g_fresh[index].blocks, dung_bg2, sizeof(g_fresh[index].blocks));
    memcpy(g_ram, ram, sizeof(ram));
    g_fresh[index].on = true, g_fresh[index].flags = flags;
  }
  return g_fresh[index].blocks;
}

uint16 Seamless_BlockAt(uint16 x, uint16 y) {
  const int area = Seamless_AreaAt(x, y);
  if (area < 0) return 0;
  const uint16 *map = area == (overworld_screen_index & 0x3f) ? dung_bg2 : Seamless_Map(area);
  return map[(y - TopOf(area)) / 16 * 64 + (x - LeftOf(area)) / 16];
}

const uint8 *Seamless_Loaded(int area) {
  const int index = area | (overworld_screen_index & 0x40);
  return g_kept[index].on && g_kept[index].flags == save_ow_event_info[index] ? g_kept[index].loaded : NULL;
}

void Seamless_Forget(void) {
  for (int i = 0; i < 128; i++) g_kept[i].on = false;
  Hd2dFar_ForgetAreas();
}

void Seamless_ShowLoaded(bool on) {
  Kept *k = &g_kept[overworld_screen_index & 0x7f];
  static int shown;
  if (!on) { g_kept[shown].on = false; return; }
  shown = overworld_screen_index & 0x7f;
  k->on = true, k->flags = save_ow_event_info[shown];
  memcpy(k->blocks, dung_bg2, sizeof(k->blocks));
}

static bool Touch(int a, int b) {
  const int ax = LeftOf(a), ay = TopOf(a), as = SizeOf(a), bx = LeftOf(b), by = TopOf(b), bs = SizeOf(b);
  return ax <= bx + bs && bx <= ax + as && ay <= by + bs && by <= ay + as;
}

// Keeps the loaded area as it is, for when Link turns around.
static void Keep(void) {
  Kept *k = &g_kept[overworld_screen_index & 0x7f];
  k->on = true, k->flags = save_ow_event_info[overworld_screen_index & 0x7f];
  memcpy(k->blocks, dung_bg2, sizeof(k->blocks));
  // Whoever has been started and is not there any more is dead.
  memcpy(k->loaded, overworld_sprite_was_loaded, sizeof(k->loaded));
  for (int i = 0; i < 16; i++) {
    const uint16 home = sprite_N_word[i];
    if (sprite_state[i] >= 8 && home < 0x1000) k->loaded[home >> 3] &= ~(0x80 >> (home & 7));
  }
  Hd2dFar_KeepArea(overworld_screen_index);
}

static bool HasWorldBounds(void) {
  return ow_scroll_vars0.ystart == 0 && ow_scroll_vars0.yend == 0xe00 + 0x11e && ow_scroll_vars0.xstart == 0 && ow_scroll_vars0.xend == 0xe00 + 0x100;
}
static void SetWorldBounds(void) {
  ow_scroll_vars0.ystart = 0, ow_scroll_vars0.yend = 0xe00 + 0x11e, ow_scroll_vars0.xstart = 0, ow_scroll_vars0.xend = 0xe00 + 0x100;
}

static int Clamp(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

static void MoveCamera(int dx, int dy) {
  BG2HOFS_copy2 += dx, camera_x_coord_scroll_low += dx, camera_x_coord_scroll_hi += dx;
  BG2VOFS_copy2 += dy, camera_y_coord_scroll_low += dy, camera_y_coord_scroll_hi += dy;
}

// Which part of the area lies in the tilemap of the 2D picture. It goes with the place of the camera.
static void SetMapWindow(void) {
  const int area = overworld_screen_index, most = SizeOf(area) - 256;
  const int x = Clamp((int16)BG2HOFS_copy2 - LeftOf(area), 0, most), y = Clamp((int16)BG2VOFS_copy2 - TopOf(area), 0, most);
  map16_load_src_off = (y >> 4) << 7 | (x >> 4) << 1;
  map16_load_var2 = (map16_load_src_off - 0x400 & 0xf80) >> 7;
  map16_load_dst_off = (map16_load_src_off - 0x10 & 0x3e) >> 1;
  overworld_unk1_neg = y & 15, overworld_unk1 = -(y & 15);
  overworld_unk3_neg = x & 15, overworld_unk3 = -(x & 15);
}

// Back to the original: the camera stops at the borders again, and the 2D picture needs its tilemap.
static void Settle(void) {
  const int area = overworld_screen_index;
  Overworld_SetCameraBoundaries(overworld_area_is_big != 0, area & 0x3f);
  MoveCamera(Clamp((int16)BG2HOFS_copy2, ow_scroll_vars0.xstart, ow_scroll_vars0.xend) - (int16)BG2HOFS_copy2,
             Clamp((int16)BG2VOFS_copy2, ow_scroll_vars0.ystart, ow_scroll_vars0.yend) - (int16)BG2VOFS_copy2);
  SetMapWindow();
  const uint8 sub = submodule_index, light = INIDISP_copy;
  Overworld_LoadAmbientOverlayFalse();
  submodule_index = sub, INIDISP_copy = light;
  Overworld_SetFixedColAndScrollIfNeeded();
}

void Seamless_BeginStep(void) {
  if (!Outdoors()) return;
  const bool on = Seamless_On(), world = HasWorldBounds();
  if (on && !world) SetWorldBounds();
  if (!on && world) Settle();
  // The old music fades out while Link goes on, then the new one begins.
  if (seamless_music_timer && !--seamless_music_timer && music_unk1 == 0xf1)
    music_control = overworld_music[BYTE(overworld_screen_index)] & 0xf;
}

void Seamless_FollowLink(void) {
  if (!Seamless_On()) return;
  // The two limits between which Link can walk while the camera stands still lie around these.
  const int z = allow_scroll_z && link_z_coord != 0xffff ? link_z_coord : 0;
  int dx = 0, dy = 0;
  const int x = (int16)(link_x_coord + 8), y = (int16)(link_y_coord - z + 12);
  if (x < (int16)camera_x_coord_scroll_hi - 2) dx = x - ((int16)camera_x_coord_scroll_hi - 2);
  if (x > (int16)camera_x_coord_scroll_low + 2) dx = x - ((int16)camera_x_coord_scroll_low + 2);
  if (y < (int16)camera_y_coord_scroll_hi - 2) dy = y - ((int16)camera_y_coord_scroll_hi - 2);
  if (y > (int16)camera_y_coord_scroll_low + 2) dy = y - ((int16)camera_y_coord_scroll_low + 2);
  dx = Clamp((int16)BG2HOFS_copy2 + Clamp(dx, -3, 3), ow_scroll_vars0.xstart, ow_scroll_vars0.xend) - (int16)BG2HOFS_copy2;
  dy = Clamp((int16)BG2VOFS_copy2 + Clamp(dy, -3, 3), ow_scroll_vars0.ystart, ow_scroll_vars0.yend) - (int16)BG2VOFS_copy2;
  MoveCamera(dx, dy);
}

void Seamless_Pretend(int area) {
  const int index = area | (overworld_screen_index & 0x40);
  const uint16 *map = Seamless_Map(area);
  memcpy(dung_bg2, map, kBlocks * 2);
  overworld_screen_index = overworld_area_index = index;
  Overworld_LoadGFXAndScreenSize();
  overworld_area_is_big &= 0xff;
}

static bool OnMountain(int area) { area &= 0x3f; return area == 3 || area == 5 || area == 7; }

void Seamless_LoadDrawings(int old) {
  const int area = overworld_screen_index;
  if (OnMountain(old) != OnMountain(area)) {  // lava or clouds move there instead of water, and the rock is brown
    DecompressAnimatedOverworldTiles(OnMountain(area) ? 0x58 : 0x5a);
    OverworldLoadScreensPaletteSet();
  }
  InitializeTilesets();
  Overworld_LoadPalettes(kOverworldBgPalettes[area], overworld_sprite_palettes[area]);
}

static void Upload(void) {  // what the game has prepared for the next pause between two pictures
  NMI_DoUpdates();
  nmi_disable_core_updates = 0;
}

static void Enter(int area) {
  const int old = overworld_screen_index, index = area | savegame_is_darkworld;
  Keep();
  if (old == 0x2a) sound_effect_ambient = 0x80;  // the flute boy falls silent
  // Places the game resets when Link walks out of an area.
  save_ow_event_info[0x3b] &= ~0x20, save_ow_event_info[0x7b] &= ~0x20;
  save_dung_info[267] &= ~0x80, save_dung_info[40] &= ~0x100;

  Seamless_Pretend(area);  // this time for good
  if (SizeOf(area) == 512)  // a small one is alone
    for (int i = 0; i < kBlocks; i++) if ((i & 63) >= 32 || i >= 32 * 64) dung_bg2[i] = 0;
  for (int i = 0; i < 64; i++) dung_bg1[i] = 0xdc4;
  BYTE(overworld_right_bottom_bound_for_scroll) = 0xe4;
  BYTE(ow_entrance_value) = 0, BYTE(big_rock_starting_address) = 0;
  num_memorized_tiles = 0;
  link_quadrant_x = 0, link_quadrant_y = 2, quadrant_fullsize_x = quadrant_fullsize_y = 2;
  overworld_screen_trans_dir_bits = overworld_screen_trans_dir_bits2 = 0;
  flag_overworld_area_did_change = 1;

  Seamless_LoadDrawings(old);
  Palette_SpecialOw();
  Overworld_CopyPalettesToCache();
  // Only the woods and the rain have a picture of their own that lies over everything.
  const uint8 sub = submodule_index;
  if (!(index & 0x3f)) DecodeAnimatedSpriteTile_variable(0x1e);
  if (!(old & 0x3f) || !(index & 0x3f) || old == 0x70 || index == 0x70) {
    submodule_index = 14;
    Overworld_LoadOverlays2();
    submodule_index = sub;
    Upload();
  }
  if (index & 0x3f) Overworld_SetFixedColAndScrollIfNeeded();
  SetMapWindow();

  Sprite_InitializeSlots();  // the ones of the old area go
  Sprite_OverworldReloadAll_justLoad_Seamless(index);
  Follower_Disable();

  const uint8 music = overworld_music[index];
  sound_effect_ambient = music & 0xf0 ? music >> 4 : 5;
  if (!ZeldaIsPlayingMusicTrack(music & 0xf) && !seamless_music_timer) music_control = 0xf1, seamless_music_timer = kMusicFades;

  for (int i = 0; i < 128; i++)
    if (i == index || (i ^ index) & 0x40 || !Touch(i & 0x3f, area)) g_kept[i].on = false;
  Hd2dFar_ForgetAreas();
}

bool Seamless_EndStep(void) {
  if (!Seamless_On()) return false;
  overworld_screen_trans_dir_bits2 = 0;  // nothing scrolls in from the side, the 3D view has all of the map
  if (submodule_index || main_module_index != 9 || trigger_special_entrance) return true;
  // His feet decide, and he has to be over there by some pixels: who walks along a border does not change the area all the time.
  const int x = (int16)(link_x_coord + 8), y = (int16)(link_y_coord + 16), here = overworld_screen_index & 0x3f, kPast = 3;
  const int area = Seamless_AreaAt(x, y);
  if (area < 0 || area == here) return true;
  const int left = LeftOf(here), top = TopOf(here), size = SizeOf(here);
  if (x >= left - kPast && y >= top - kPast && x < left + size + kPast && y < top + size + kPast) return true;
  Enter(area);
  return true;
}
