// A stand-in for PoE Fixer: loads the built DLL, gives it made-up items and writes the frames as pictures.
// Usage: host <MarketPricer folder> <output folder> <seconds> [check: the price check window instead of the settings]. It searches the real trade site for a few items
// (unless the settings in the folder turn that off).
#include "plugin_sdk/PluginSDK.h"
#include "imgui/imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <vector>

struct Mod { const char* key; const char* text; float v0, v1; int kind = PSDK_MOD_KIND_EXPLICIT; };
struct Thing { uintptr_t at; int inv, x, y, w, h, stack; const char* base; const char* name; int rarity, ilvl; bool identified; std::vector<Mod> mods; std::array<int, 3> def{}; };
static std::vector<Thing> g_items = {
    { 1020, 1, 0, 2, 1, 1, 1, "Diamond", "Heart of the Well", 3, 79, true, { { "non_skill_base_all_damage_%_to_gain_as_cold", "Gain 15% of Damage as Extra Cold Damage", 15, 0 }, { "non_skill_base_all_damage_%_to_gain_as_lightning", "Gain 14% of Damage as Extra Lightning Damage", 14, 0 } } },
    { 1023, 1, 3, 3, 2, 1, 1, "Mail Belt", "Coward's Legacy", 3, 79, true, { { "BeltImplicitCharmSlots2", "Has 2 Charm Slots", 2, 0, PSDK_MOD_KIND_IMPLICIT }, { "BeltImplicitCharmSlots1", "Has 1 Charm Slot", 1, 0, PSDK_MOD_KIND_IMPLICIT }, { "additional_dexterity", "+21 to Dexterity", 21, 0 } } },
    { 1024, 1, 6, 3, 1, 1, 1, "Diamond", "Pale Sovereign's Demand", 3, 82, true, { { "unique_jewel_conquerors_demand_lesser_affinity_selection", "Grants Lesser Aegis Affinity", 11, 0 }, { "unique_jewel_conquerors_demand_medium_affinity_selection", "Grants Moderate Enhancement Affinity", 41, 0 }, { "unique_jewel_conquerors_demand_greater_affinity_selection", "Grants Greater Menace Affinity", 12, 0 } } },
    { 1025, 1, 7, 3, 1, 1, 1, "Diamond", "Pale Sovereign's Demand", 3, 82, true, { { "unique_jewel_conquerors_demand_lesser_affinity_selection", "", 11, 0 }, { "unique_jewel_conquerors_demand_medium_affinity_selection", "", 41, 0 }, { "unique_jewel_conquerors_demand_greater_affinity_selection", "", 12, 0 } } },   // the program has no text for them
    { 1021, 1, 1, 2, 1, 1, 1, "Diamond", "Heart of the Well", 3, 79, false, {} },
    { 1026, 1, 8, 3, 2, 1, 1, "Heavy Belt", "", 3, 80, false, {} },   // its picture tells no name
    { 1027, 1, 3, 2, 1, 1, 1, "Diamond", "Heart of the Well", 3, 79, true, { { "UniqueHeartJewelVeiledPrefix1", "", 0, 0 }, { "UniqueHeartJewelVeiledPrefix2", "", 0, 0 }, { "UniqueHeartJewelVeiledSuffix1", "", 0, 0 }, { "UniqueHeartJewelVeiledSuffix2", "", 0, 0 } } },   // nothing revealed
    { 1022, 1, 2, 2, 1, 1, 1, "Diamond", "Alike Gem", 3, 79, true, { { "UniqueGlobalChaosSpellGemsLevel1", "+1 to Level of all Chaos Spell Skills", 1, 0 } } },   // no rolls
    { 1001, 1, 0, 0, 1, 1, 7, "Divine Orb", "", -1, 0, true, {} },
    { 1002, 1, 1, 0, 1, 1, 20, "Exalted Orb", "", -1, 0, true, {} },
    { 1003, 1, 2, 0, 1, 1, 1, "Sapphire Ring", "Doom Loop", 2, 80, true, { { "base_maximum_life", "+110 to maximum Life", 110, 0 }, { "base_item_found_rarity_+%", "25% increased Rarity of Items found", 25, 0 }, { "base_fire_damage_resistance_%", "+40% to Fire Resistance", 40, 0 }, { "base_lightning_damage_resistance_%", "+38% to Lightning Resistance", 38, 0 } } },
    { 1004, 1, 3, 0, 2, 2, 1, "Warlock Leggings", "Rune Pace", 2, 81, true, { { "base_movement_velocity_+%", "35% increased Movement Speed", 35, 0 }, { "local_armour_and_energy_shield_+%", "98% increased Armour and Energy Shield", 98, 0 }, { "base_maximum_life", "+123 to maximum Life", 123, 0 }, { "base_cold_damage_resistance_%", "+26% to Cold Resistance", 26, 0 } }, { 120, 0, 42 } },
    { 1005, 1, 5, 0, 1, 1, 1, "Emerald Ring", "Weak Coil", 2, 20, true, { { "base_maximum_mana", "+20 to maximum Mana", 20, 0 } } },
    { 1006, 1, 6, 0, 2, 1, 1, "Heavy Belt", "", 2, 80, false, {} },
    { 1007, 1, 8, 0, 1, 1, 1, "Fireball", "", -1, 0, true, {} },
    { 2001, 40, 0, 0, 2, 1, 1, "Heavy Belt", "Headhunter", 3, 80, true, { { "base_maximum_life", "+60 to maximum Life", 60, 0 }, { "additional_strength", "+50 to Strength", 50, 0 } } },
    { 2002, 40, 2, 0, 1, 1, 3, "Chaos Orb", "", -1, 0, true, {} },
    { 3001, PSDK_INVENTORY_ID_RITUAL_SHOP, 0, 0, 1, 1, 1, "Amethyst Ring", "Grim Eye", 2, 80, true, { { "base_item_found_rarity_+%", "17% increased Rarity of Items found", 17, 0 }, { "base_chaos_damage_resistance_%", "+22% to Chaos Resistance", 22, 0 }, { "base_maximum_life", "+85 to maximum Life", 85, 0 } } },
    { 3002, PSDK_INVENTORY_ID_RITUAL_SHOP, 1, 0, 1, 1, 5, "Exalted Orb", "", -1, 0, true, {} },
    { 1008, 1, 9, 0, 1, 1, 1, "Gold Ring", "", 1, 80, true, { { "base_item_found_rarity_+%", "18% increased Rarity of Items found", 18, 0 } } },
    { 1009, 1, 10, 0, 1, 1, 1, "Gold Ring", "", 1, 80, false, { { "base_item_found_rarity_+%", "18% increased Rarity of Items found", 18, 0 } } },   // identified after 2.5 seconds
    { 4001, PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST + 3, 0, 0, 1, 1, 3, "Divine Orb", "", -1, 0, true, {} },
    { 4002, PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST + 3, 1, 0, 1, 1, 1, "Ruby Ring", "Doom Loop", 2, 80, true, { { "base_maximum_life", "+118 to maximum Life", 118, 0 } } },
    { 4003, 40, 6, 0, 1, 1, 1, "Iron Ring", "", 0, 3, true, {} },
    { 4010, 40, 0, 2, 1, 1, 1, "Waystone (Tier 15)", "Dark Path", 2, 79, true, { { "map_item_drop_quantity_+%", "10% increased Quantity of Items found", 10, 0 } } },
    { 4011, 40, 1, 2, 1, 1, 1, "Urn Relic", "", 1, 80, true, { { "base_maximum_life", "+20 to maximum Life", 20, 0 } } },
    { 4012, 40, 2, 2, 1, 1, 1, "Ruby", "", 1, 80, true, { { "base_maximum_life", "+20 to maximum Life", 20, 0 } } },
    { 4013, 40, 3, 2, 1, 1, 1, "Vision Rune", "", -1, 0, true, {} },
    { 4014, 40, 4, 2, 1, 1, 1, "Uncut Skill Gem (Level 19)", "", -1, 0, true, {} },
    { 4015, 40, 5, 2, 1, 1, 1, "Temple Tablet", "", 1, 80, true, { { "map_item_drop_quantity_+%", "10% increased Quantity of Items found", 10, 0 } } },
    { 4016, 40, 6, 2, 1, 1, 1, "Fox Idol", "", -1, 0, true, {} },
    { 4017, 40, 7, 2, 1, 1, 1, "Gold Ring", "Meh Coil", 2, 80, true, { { "base_maximum_life", "+30 to maximum Life", 30, 0 }, { "base_fire_damage_resistance_%", "+12% to Fire Resistance", 12, 0 } } },
    { 4018, 40, 8, 2, 1, 1, 1, "Gold Ring", "", 1, 82, true, { { "base_item_found_rarity_+%", "19% increased Rarity of Items found", 19, 0 } } },
    { 4020, 40, 10, 2, 1, 1, 1, "Gold Ring", "", 1, 82, true, { { "base_item_found_rarity_+%", "21% increased Rarity of Items found", 21, 0 }, { "base_maximum_life", "+101 to maximum Life", 101, 0 } } },
    { 4019, 40, 9, 2, 1, 1, 1, "Gold Ring", "", 0, 82, true, {} },
    { 4501, 170, 0, 0, 1, 1, 10, "Divine Orb", "", -1, 0, true, {} },
    { 4502, 170, 1, 0, 1, 1, 50, "Chaos Orb", "", -1, 0, true, {} },
    { 4503, 171, 0, 0, 1, 1, 1, "Pearl Ring", "Far Coil", 2, 82, true, { { "base_maximum_life", "+119 to maximum Life", 119, 0 }, { "base_item_found_rarity_+%", "27% increased Rarity of Items found", 27, 0 } } },
    { 4504, 171, 1, 0, 1, 1, 1, "Waystone (Tier 15)", "Far Path", 2, 79, true, { { "map_item_drop_quantity_+%", "10% increased Quantity of Items found", 10, 0 } } },
    { 4506, 172, 0, 0, 1, 1, 1, "Topaz Ring", "Late Coil", 2, 82, true, { { "base_maximum_life", "+109 to maximum Life", 109, 0 }, { "base_item_found_rarity_+%", "26% increased Rarity of Items found", 26, 0 } } },
    { 4505, -2147483645, 0, 0, 1, 1, 100, "Divine Orb", "", -1, 0, true, {} },
    { 5001, 0, 200, 520, 1, 1, 1, "Divine Orb", "", -1, 0, true, {} },
    { 5002, 0, 420, 520, 1, 1, 1, "Gold Amulet", "", 2, 80, false, {} },
    { 5004, 0, 420, 600, 1, 1, 9, "Orb of Annulment", "", -1, 0, true, {} },
    { 5003, 0, 640, 520, 1, 1, 1, "Ruby Ring", "Sol Knot", 2, 80, true, { { "base_item_found_rarity_+%", "28% increased Rarity of Items found", 28, 0 }, { "base_maximum_life", "+118 to maximum Life", 118, 0 }, { "base_fire_damage_resistance_%", "+41% to Fire Resistance", 41, 0 } } },
};
static const std::map<std::string, float> g_price = { { "Divine Orb", 60.f }, { "Exalted Orb", 0.05f }, { "Chaos Orb", 1.f }, { "Headhunter", 9000.f }, { "Heart of the Well", 5.f }, { "Alike Gem", 6.f }, { "Coward's Legacy", 1.f }, { "Orb of Annulment", 10.f } };
static const char* PathOf(const Thing& t) { return std::strstr(t.base, "Orb") ? "Metadata/Items/Currency/SomeOrb" : "Metadata/Items/Weapons/SomeItem"; }
static const Thing* Find(uintptr_t a) { if (a > 6000) a -= 1000; for (const Thing& t : g_items) if (t.at == a) return &t; return nullptr; }
static uintptr_t A(const void* p) { return reinterpret_cast<uintptr_t>(p); }
static size_t Give(const char* s, char* buf, size_t size) { const size_t n = std::strlen(s) + 1; if (buf && size >= n) std::memcpy(buf, s, n); return n; }
static int32_t PriceOf(const char* name, PriceResultAbi* out) {
    const auto it = g_price.find(name);
    if (it == g_price.end()) return 0;
    *out = {}; out->found = 1; out->chaos = it->second; out->divine = it->second / 60; out->exalt = it->second / 0.05f;
    strcpy_s(out->category, std::string(name) == "Headhunter" ? "accessory" : std::string(name) == "Heart of the Well" || std::string(name) == "Alike Gem" ? "jewel" : "Currency");
    return 1;
}
static const bool g_tabs = std::getenv("HOST_TABS") != nullptr;   // the stash also has lists of its own: 174 is the open tab, 170 to 172 are closed, a negative one is for sale
static struct { int id; float x, y; int w, h; const char* name; } g_grids[] = { { 1, 40, 60, 12, 5, "MainInventory1" }, { 40, 700, 60, 12, 12, "Stash" }, { PSDK_INVENTORY_ID_RITUAL_SHOP, 40, 380, 6, 2, "Ritual" }, { PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST + 3, 40, 540, 6, 3, "MerchantTab" } };
static bool g_closed = false;   // the windows, by the script
static InventoryAbi Grid(int id) { InventoryAbi a{}; for (const auto& g : g_grids) if (g.id == id) { a.inventory_id = id; a.total_boxes_x = g.w; a.total_boxes_y = g.h; a.address = 1; a.grid_screen_x = g.x; a.grid_screen_y = g.y; a.cell_size = 50; a.grid_valid = !g_closed; a.server_request_counter = 1; } return a; }
static void Items(int id, PsdkInventoryItemVisitorFn cb, void* ud) {
    static const ULONGLONG began = GetTickCount64(); if (id == 172 && GetTickCount64() - began < 8000) return;   // opened later
    for (const Thing& t : g_items) if (id && t.inv == (id == 174 ? 40 : id)) {
        InventoryItemAbi i{}; i.address = t.at; i.slot_x = t.x; i.slot_y = t.y; i.width = t.w; i.height = t.h; i.stack_count = t.stack; i.path_addr = A(PathOf(t)); i.base_type_name_addr = A(t.base); i.unique_name_addr = A(t.name);
        if (!cb(&i, ud)) return;
    }
}
static int64_t __stdcall Nothing() { return 0; }
static int g_messages = 0;
static uintptr_t g_selected = 0;
// HOST_FAULT, four seconds after the start (or at once with HOST_FAULT_NOW): "prices" = the price list is gone, "pad" = the game speaks of a controller though the mouse is used, "slow" = every frame is slow.
static bool Fault(const char* name) { static const ULONGLONG began = GetTickCount64(); static const char* const f = std::getenv("HOST_FAULT"); return f && !std::strcmp(f, name) && GetTickCount64() - began > (std::getenv("HOST_FAULT_NOW") ? 0u : 4000u); }

static HostAbi Host() {
    HostAbi h;
    auto* p = reinterpret_cast<void**>(&h);
    for (size_t i = 0; i < sizeof(h) / sizeof(void*); ++i) p[i] = reinterpret_cast<void*>(&Nothing);
    h.version = PLUGIN_SDK_VERSION; h.size_bytes = sizeof(HostAbi); h.d3d_device = nullptr; h.imgui_context = ImGui::GetCurrentContext();
    h.game.get_snapshot = [](SnapshotAbi* o) { *o = {}; o->game_state = PSDK_GAME_STATE_IN_GAME; o->is_attached = 1; o->screen_width = 1400; o->screen_height = 760; o->area_change_counter = 1; o->vitals.is_town_or_hideout = 1; };
    h.game.get_state = [] { return static_cast<int32_t>(PSDK_GAME_STATE_IN_GAME); };
    h.game.is_attached = h.game.is_in_game = h.game.is_foreground = [] { return 1; };
    h.game.get_screen_size = [](float* w, float* t) { *w = 1400; *t = 760; };
    h.entities.enumerate = [](PsdkEntityVisitorFn cb, void* ud) { for (const Thing& t : g_items) if (!t.inv) { EntityInfoAbi e{}; ComponentAddressesAbi c{}; e.address = t.at; e.id = static_cast<uint32_t>(t.at); e.entity_type = PSDK_ENTITY_TYPE_ITEM; e.entity_subtype = PSDK_ENTITY_SUBTYPE_WORLD_ITEM; e.world_x = static_cast<float>(t.x); e.world_y = static_cast<float>(t.y); if (!cb(&e, &c, ud)) return; } };
    h.get_world_item_inner = [](uintptr_t at, EntityInfoAbi* e, ComponentAddressesAbi* c) { *e = {}; *c = {}; e->address = at + 1000; return Find(at) ? 1 : 0; };
    h.render.world_to_screen = [](float x, float y, float, float* sx, float* sy) { *sx = x; *sy = y; return 1; };
    h.inventory.get = [](int32_t id, InventoryAbi* o) { *o = Grid(id); return o->inventory_id ? 1 : 0; };
    h.inventory.enumerate = [](PsdkInventoryVisitorFn cb, void* ud) { for (const auto& g : g_grids) { if (g.id >= PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST) continue; const InventoryAbi a = Grid(g.id); if (!cb(&a, ud)) return; } if (g_tabs) for (const int id : { 174, 170, 171, 172, -2147483645 }) { InventoryAbi a{}; a.inventory_id = id; a.total_boxes_x = 53; a.total_boxes_y = 4; a.address = 2; a.server_request_counter = 1; if (!cb(&a, ud)) return; } };
    h.inventory.enumerate_items = Items;
    // HOST_STASH: "device" = the window with items is not the stash, "small" = it is, but with few cells.
    static const char* const stash = std::getenv("HOST_STASH");
    if (stash) { g_grids[1].w = 9; g_grids[1].h = 1; }
    h.enumerate_stash_tabs = [](int32_t, PsdkStashTabVisitorFn, void*, StashTabAbi*) { return static_cast<int32_t>(stash && !std::strcmp(stash, "device") ? -1 : 0); };
    h.read_inventory_snapshot = [](int32_t id, InventoryAbi* o, uint64_t* stamp, uint64_t* area, PsdkInventoryItemVisitorFn cb, void* ud) { *o = Grid(id); if (!o->inventory_id) return 0; *stamp = GetTickCount64(); *area = 1; Items(id, cb, ud); return 1; };
    h.inventory.get_name = [](int32_t id) { for (const auto& g : g_grids) if (g.id == id) return g.name; return ""; };
    h.inventory.read_item_rarity = [](uintptr_t a) { const Thing* t = Find(a); return t ? t->rarity : -1; };
    h.inventory.read_item_stack_count = [](uintptr_t a) { const Thing* t = Find(a); return t ? t->stack : 0; };
    h.inventory.read_item_base_type_name = [](uintptr_t a, char* b, size_t n) { const Thing* t = Find(a); return t ? Give(t->base, b, n) : size_t{ 0 }; };
    h.inventory.read_item_unique_name = [](uintptr_t a, char* b, size_t n) { const Thing* t = Find(a); return t ? Give(t->name, b, n) : size_t{ 0 }; };
    h.inventory.read_item_path = [](uintptr_t a, char* b, size_t n) { const Thing* t = Find(a); return t ? Give(PathOf(*t), b, n) : size_t{ 0 }; };
    h.inventory.read_item_mods_summary = [](uintptr_t a, ItemModsSummaryAbi* o) { const Thing* t = Find(a); if (!t || t->rarity < 0) return 0; *o = {}; o->valid = 1; o->rarity = t->rarity; o->item_level = t->ilvl; o->is_identified = t->identified; return 1; };
    h.inventory.enumerate_item_mods_by_entity = [](uintptr_t a, PsdkModVisitorFn cb, void* ud) { if (const Thing* t = Find(a)) for (const Mod& m : t->mods) { ModAbi o{}; o.generation_type = std::strstr(m.key, "resistance") ? 2 : 1; o.value0 = m.v0; o.value1 = m.v1; o.name_addr = o.stat_key_addr = A(m.key); o.affix_name_addr = A(""); o.id_addr = A(m.key); if (!cb(&o, static_cast<PsdkModKind>(m.kind), ud)) return; } };
    h.read_item_base_stats = [](uintptr_t a, int32_t* o) { const Thing* t = Find(a); if (!t || !(t->def[0] + t->def[1] + t->def[2])) return 0; o[0] = t->def[0]; o[1] = t->def[1]; o[2] = t->def[2]; o[3] = 0; return 1; };
    h.format_stat_description = [](const char* key, float v0, float, char* o, int32_t n) { for (const Thing& t : g_items) for (const Mod& m : t.mods) if (!std::strcmp(m.key, key) && m.v0 == v0) { strcpy_s(o, n, m.text); return static_cast<int32_t>(std::strlen(m.text)); } return 0; };
    // The game's interface as far as Market::Hover reads it, with a controller once an item is selected.
    static uintptr_t manager[0x200], root[0x40], cell[0x100];
    root[0x90 / 8] = reinterpret_cast<uintptr_t>(manager); manager[0x850 / 8] = reinterpret_cast<uintptr_t>(cell);
    h.ui.get_ui_root = [] { cell[0x4E0 / 8] = g_selected; return g_selected ? reinterpret_cast<uintptr_t>(root) : uintptr_t{ 0 }; };
    h.gamepad_get_status = [](void*, GamepadStatusAbi* o) { o->controller_ui = g_selected || Fault("pad") ? 1 : 0; return int32_t{ 1 }; };
    h.memory.read = [](uintptr_t at, void* to, size_t size) {
        for (const auto& [from, bytes] : { std::pair{ reinterpret_cast<uintptr_t>(manager), sizeof(manager) }, { reinterpret_cast<uintptr_t>(root), sizeof(root) }, { reinterpret_cast<uintptr_t>(cell), sizeof(cell) } })
            if (at >= from && at + size <= from + bytes) { std::memcpy(to, reinterpret_cast<const void*>(at), size); return int32_t{ 1 }; }
        return int32_t{ 0 };
    };
    h.memory.read_string = [](uintptr_t a, char* b, size_t n) { return a ? Give(reinterpret_cast<const char*>(a), b, n) : size_t{ 0 }; };
    h.log.log = [](const char* level, const char* text) { ++g_messages; std::printf("log %s: %s\n", level, text); };
    h.prices.lookup_price = PriceOf;
    h.prices.get_rates = [](float* d, float* e) { *d = 60; *e = 0.05f; };
    h.prices.get_status = [](PriceStatusAbi* o) { *o = {}; if (Fault("slow")) Sleep(40); if (Fault("prices")) return; o->loaded = 1; o->total_items = 5; o->divine_in_chaos = 60; o->exalted_in_chaos = 0.05f; };
    h.get_prices_revision = [] { return uint64_t{ 1 }; };
    h.lookup_price_by_item = [](uintptr_t a, PriceResultAbi* o, char* name, int32_t n) { const Thing* t = Find(a); *o = {}; if (!t) return 0; const char* s = t->rarity == 3 ? t->name : t->base; strcpy_s(name, n, s); return PriceOf(s, o); };
    return h;
}

// Draws ImGui's triangles into a bitmap.
static std::vector<uint32_t> g_pixels;
static void Raster(ImDrawData* dd, int W, int H) {
    for (ImTextureData* t : *dd->Textures) if (t->Status == ImTextureStatus_WantCreate || t->Status == ImTextureStatus_WantUpdates) { t->SetTexID(static_cast<ImTextureID>(A(t))); t->SetStatus(ImTextureStatus_OK); }
    for (const ImDrawList* l : dd->CmdLists) for (const ImDrawCmd& c : l->CmdBuffer) {
        if (c.UserCallback) continue;
        auto* tex = reinterpret_cast<ImTextureData*>(static_cast<uintptr_t>(c.GetTexID()));
        for (unsigned i = 0; i + 2 < c.ElemCount; i += 3) {
            const ImDrawVert* v[3]; for (int k = 0; k < 3; ++k) v[k] = &l->VtxBuffer[l->IdxBuffer[c.IdxOffset + i + k] + c.VtxOffset];
            const float area = (v[1]->pos.x - v[0]->pos.x) * (v[2]->pos.y - v[0]->pos.y) - (v[2]->pos.x - v[0]->pos.x) * (v[1]->pos.y - v[0]->pos.y);
            if (area == 0) continue;
            const int x0 = (int)max(max(c.ClipRect.x, 0.f), floorf(min(min(v[0]->pos.x, v[1]->pos.x), v[2]->pos.x))), x1 = (int)min(min(c.ClipRect.z, (float)W), ceilf(max(max(v[0]->pos.x, v[1]->pos.x), v[2]->pos.x)));
            const int y0 = (int)max(max(c.ClipRect.y, 0.f), floorf(min(min(v[0]->pos.y, v[1]->pos.y), v[2]->pos.y))), y1 = (int)min(min(c.ClipRect.w, (float)H), ceilf(max(max(v[0]->pos.y, v[1]->pos.y), v[2]->pos.y)));
            for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
                const float px = x + .5f, py = y + .5f;
                const float a = ((v[1]->pos.x - px) * (v[2]->pos.y - py) - (v[2]->pos.x - px) * (v[1]->pos.y - py)) / area, b = ((v[2]->pos.x - px) * (v[0]->pos.y - py) - (v[0]->pos.x - px) * (v[2]->pos.y - py)) / area, g = 1 - a - b;
                if (a < 0 || b < 0 || g < 0) continue;
                const float w[3] = { a, b, g }; float col[4]{}, u = 0, t = 0;
                for (int k = 0; k < 3; ++k) { u += w[k] * v[k]->uv.x; t += w[k] * v[k]->uv.y; for (int q = 0; q < 4; ++q) col[q] += w[k] * ((v[k]->col >> (8 * q)) & 255); }
                float alpha = col[3] / 255;
                if (tex) { const int tx = min((int)(u * tex->Width), tex->Width - 1), ty = min((int)(t * tex->Height), tex->Height - 1); const auto* s = static_cast<const unsigned char*>(tex->GetPixelsAt(tx, ty)); alpha *= s[tex->BytesPerPixel == 4 ? 3 : 0] / 255.f; }
                uint32_t& d = g_pixels[y * W + x]; uint32_t out = 0xFF000000;
                for (int q = 0; q < 3; ++q) out |= (uint32_t)(((d >> (8 * q)) & 255) * (1 - alpha) + col[q] * alpha) << (8 * (2 - (2 - q)));
                d = out;
            }
        }
    }
}
static void Save(const std::string& path, int W, int H) {
    std::ofstream f(path, std::ios::binary); f << "P6\n" << W << " " << H << "\n255\n";
    for (const uint32_t p : g_pixels) { const char c[3] = { (char)(p & 255), (char)((p >> 8) & 255), (char)((p >> 16) & 255) }; f.write(c, 3); }
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string folder = argv[1], out = argv[2];
    const HMODULE dll = LoadLibraryA((folder + "\\MarketPricer.dll").c_str());
    if (!dll) { std::printf("not loaded: %lu\n", GetLastError()); return 1; }
    const auto info = reinterpret_cast<PluginGetInfoFunc>(GetProcAddress(dll, "PluginSDK_GetInfo"))();
    std::printf("%s %s sdk %d imgui %d (%s)\n", info->id, info->version, info->sdk_version, info->imgui_version_num, info->author);
    ImGui::CreateContext(); ImGuiIO& io = ImGui::GetIO(); io.DisplaySize = { 1400, 760 }; io.IniFilename = nullptr; io.DeltaTime = 1 / 30.f; io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    auto* plugin = reinterpret_cast<PluginSDK::Plugin* (*)()>(GetProcAddress(dll, "CreatePlugin"))();
    const HostAbi host = Host();
    reinterpret_cast<void (*)(PluginSDK::Plugin*, const HostAbi*, const char*)>(GetProcAddress(dll, "PluginSDK_AttachHost"))(plugin, &host, folder.c_str());
    const auto bind = reinterpret_cast<void (*)(PluginSDK::Plugin*, void*)>(GetProcAddress(dll, "PluginSDK_BindImGui"));
    bind(plugin, ImGui::GetCurrentContext());
    plugin->OnEnable(true);
    const ULONGLONG start = GetTickCount64(), length = std::strtoull(argv[3], nullptr, 10) * 1000;
    double slowest = 0; int frames = 0; bool early = false;
    while (true) {
        std::string name;
        const ULONGLONG t = GetTickCount64() - start; const bool last = t >= length, shot = last || (!early && t > 1500);
        if (argc < 5 && t > length / 2) { io.AddMousePosEvent(822, 167); io.AddMouseButtonEvent(0, frames % 40 < 5); }   // the Market tab
        if (t > 2500) for (Thing& i : g_items) if (i.at == 1009) i.identified = true;
        if (argc > 4) {   // "<ms> k <key>", "<ms> m <x> <y>", "<ms> c <x> <y>", "<ms> r <x> <y>", "<ms> p <name>", "<ms> i 0" (the windows close), and for "search this first" "<ms> w <key>", "<ms> g <controller buttons>", "<ms> s <item a controller selects>" lines: the script of a player
            static std::ifstream script(argv[4]); static ULONGLONG due = 0; static char what = 0; static std::string a1, a2; static bool up = false;
            static ULONGLONG held = 0; if (held && t > held + 150) { held = 0; SetEnvironmentVariableA("MARKET_TEST_KEY", nullptr); SetEnvironmentVariableA("MARKET_TEST_PAD", nullptr); }
            if (up) { io.AddMouseButtonEvent(0, false); io.AddMouseButtonEvent(1, false); up = false; }
            else if (!what && !(script >> due >> what >> a1 && (!std::strchr("mcr", what) || script >> a2))) what = 0;
            if (what && t >= due) {
                if (what == 'k') for (HWND k = nullptr; (k = FindWindowExW(HWND_MESSAGE, k, L"STATIC", L"MarketPricerKeys")) != nullptr;) { DWORD owner = 0; GetWindowThreadProcessId(k, &owner); if (owner == GetCurrentProcessId()) PostMessageW(k, WM_HOTKEY, std::atoi(a1.c_str()), 0); }   // not a player's own copy
                if (std::strchr("mcr", what)) io.AddMousePosEvent((float)std::atoi(a1.c_str()), (float)std::atoi(a2.c_str()));
                if (what == 'c' || what == 'r') { io.AddMouseButtonEvent(what == 'r', true); up = true; }
                if (what == 'p') name = a1;
                if (what == 'w' || what == 'g') { SetEnvironmentVariableA(what == 'w' ? "MARKET_TEST_KEY" : "MARKET_TEST_PAD", a1.c_str()); held = t; }
                if (what == 'i') g_closed = a1 == "0";
                if (what == 's') g_selected = static_cast<uintptr_t>(std::atoi(a1.c_str()));
                what = 0;
            }
        }
        ImGui::NewFrame();
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        for (const auto& g : g_grids) for (int x = 0; x <= g.w; ++x) bg->AddLine({ g.x + x * 50, g.y }, { g.x + x * 50, g.y + g.h * 50 }, 0x40FFFFFF);
        for (const auto& g : g_grids) for (int y = 0; y <= g.h; ++y) bg->AddLine({ g.x, g.y + y * 50 }, { g.x + g.w * 50, g.y + y * 50 }, 0x40FFFFFF);
        for (const Thing& i : g_items) { const InventoryAbi g = Grid(i.inv); if (i.inv) bg->AddRectFilled({ g.grid_screen_x + i.x * 50 + 2, g.grid_screen_y + i.y * 50 + 2 }, { g.grid_screen_x + (i.x + i.w) * 50 - 2, g.grid_screen_y + (i.y + i.h) * 50 - 2 }, 0xFF503030); }
        LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        bind(plugin, ImGui::GetCurrentContext()); plugin->DrawUI();
        QueryPerformanceCounter(&b); if (frames > 3) slowest = max(slowest, 1000.0 * (b.QuadPart - a.QuadPart) / f.QuadPart);
        if (argc < 5) {
            ImGui::SetNextWindowPos({ 700, 130 }); ImGui::SetNextWindowSize({ 690, 620 });
            ImGui::Begin("Settings"); plugin->DrawSettings(); ImGui::End();
        }
        ImGui::Render();
        g_pixels.assign(1400 * 760, 0xFF181818); if (shot || frames < 2 || !name.empty()) Raster(ImGui::GetDrawData(), 1400, 760);
        if (shot) { Save(out + (last ? "\\last.ppm" : "\\early.ppm"), 1400, 760); early = true; }
        if (!name.empty()) Save(out + "\\" + name + ".ppm", 1400, 760);
        ++frames; if (last) break; Sleep(30);
    }
    plugin->SaveSettings();
    const ULONGLONG off = GetTickCount64(); plugin->OnDisable(); std::printf("frames %d, slowest %.2f ms, turned off in %llu ms\n", frames, slowest, GetTickCount64() - off);
    plugin->OnEnable(true); plugin->OnDisable();   // on and off again
    reinterpret_cast<void (*)(PluginSDK::Plugin*)>(GetProcAddress(dll, "DestroyPlugin"))(plugin);
    std::printf("unloaded %d\n", FreeLibrary(dll));
}
