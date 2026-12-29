#include "rts_editor_win.hpp"
#include "rts_player_win.hpp"
#include "catalog_win.hpp"
#include "studio_win.hpp"
#include "rts_behaviors.hpp"

#include <windowsx.h>
#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace sy::rts_ui {
using Text = std::wstring;
using Definition = rts::Definition;
using Id = std::uint32_t;
constexpr COLORREF ground = RGB(16,24,31), panel = RGB(26,38,48), well = RGB(12,22,30),
    edge = RGB(65,83,95), surface = RGB(35,51,64), selected = RGB(32,79,80),
    white = RGB(235,241,238), subtle = RGB(171,189,196), accent = RGB(116,224,194),
    gold = RGB(255,202,116), rose = RGB(254,140,125);

Text wide(std::string_view value) {
    auto n = MultiByteToWideChar(CP_UTF8, 0, value.data(), int(value.size()), nullptr, 0);
    Text result(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, value.data(), int(value.size()), result.data(), n);
    return result;
}
std::string utf8(std::wstring_view value) {
    auto n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), result.data(), n, nullptr, nullptr);
    return result;
}
Text read_title(HWND w) {
    Text s(GetWindowTextLengthW(w) + 1, 0);
    s.resize(GetWindowTextW(w, s.data(), int(s.size())));
    return s;
}
Text num(auto n) { return std::to_wstring(n); }
Text coordinate(Cell c) { return L"(" + num(c.x) + L", " + num(c.y) + L")"; }
void rect(HDC dc, RECT area, COLORREF color, bool frame = false) {
    SetDCBrushColor(dc, color);
    auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    if (frame) FrameRect(dc, &area, brush);
    else FillRect(dc, &area, brush);
}
void line(HDC dc, RECT area, HFONT font, COLORREF color, const Text& s, bool center = false) {
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, s.c_str(), int(s.size()), &area,
              DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX | (center ? DT_CENTER : DT_LEFT));
    SelectObject(dc, old);
}
struct Controls {
    HWND w{};
    int width{}, height{}, right{}, rw{};
    RECT map{};
    static HFONT font(int px, int weight) {
        return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    }
    HFONT title{font(21, FW_SEMIBOLD)}, normal{font(15, FW_NORMAL)}, small{font(13, FW_NORMAL)},
          button_font{font(14, FW_SEMIBOLD)};
    HBRUSH background{CreateSolidBrush(panel)}, input{CreateSolidBrush(well)};
    ~Controls() {
        for (auto f : {title, normal, small, button_font}) if (f) DeleteObject(f);
        for (auto b : {background, input}) if (b) DeleteObject(b);
    }
    void size_dialog() {
        MONITORINFO display{sizeof display};
        GetMonitorInfoW(MonitorFromWindow(GetWindow(w, GW_OWNER), MONITOR_DEFAULTTONEAREST), &display);
        const auto screen = display.rcWork;
        auto dx = [](RECT r) { return int(r.right-r.left); };
        auto dy = [](RECT r) { return int(r.bottom-r.top); };
        width = std::clamp(dx(screen)-34, 920, 1256);
        height = std::clamp(dy(screen)-54, 604, 762);
        RECT outer{0, 0, width, height};
        AdjustWindowRectEx(&outer, DWORD(GetWindowLongPtrW(w, GWL_STYLE)), FALSE, DWORD(GetWindowLongPtrW(w, GWL_EXSTYLE)));
        SetWindowPos(w, nullptr, screen.left+(dx(screen)-dx(outer))/2, screen.top+(dy(screen)-dy(outer))/2,
                     dx(outer), dy(outer), SWP_NOZORDER);
        rw = std::clamp(width*40/100, 424, 494);
        right = width-rw-21;
    }
    HWND child(int id) const { return GetDlgItem(w, id); }
    void enabled(int id, bool on) const { EnableWindow(child(id), on); }
    void set(int id, const Text& s) const { SetWindowTextW(child(id), s.c_str()); }
    std::string get(int id) const { return utf8(read_title(child(id))); }
    int pick(int id) const { return int(SendDlgItemMessageW(w, id, CB_GETCURSEL, 0, 0)); }
    void select(int id, int index) const { SendDlgItemMessageW(w, id, CB_SETCURSEL, index, 0); }
    void clear(int id) const { SendDlgItemMessageW(w, id, CB_RESETCONTENT, 0, 0); }
    void option(int id, const Text& s) const {
        SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    }
    HWND add(int id, const wchar_t* cls, const Text& s, int x, int y, int dx, int dy, DWORD style, HFONT f) {
        auto control = CreateWindowExW(0, cls, s.c_str(), WS_VISIBLE | WS_CHILD | style, x, y, dx, dy, w,
                                       reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        if (!control) throw std::runtime_error("Unable to create RTS editor controls.");
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(f), FALSE);
        return control;
    }
    void caption(const Text& s, int x, int y, int dx, int dy = 18, int id = -1) {
        add(id, L"STATIC", s, x, y, dx, dy, SS_LEFT | SS_NOPREFIX, small);
    }
    void button(int id, const Text& s, int x, int y, int dx, int dy = 28) {
        add(id, L"BUTTON", s, x, y, dx, dy, BS_OWNERDRAW | WS_TABSTOP, button_font);
    }
    void edit(int id, int x, int y, int dx, int limit = 10) {
        auto c = add(id, L"EDIT", L"", x, y, dx, 25, WS_TABSTOP | ES_AUTOHSCROLL | WS_BORDER, normal);
        SendMessageW(c, EM_SETLIMITTEXT, limit, 0);
        SendMessageW(c, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(5, 3));
    }
    void combo(int id, int x, int y, int dx) {
        auto c = add(id, L"COMBOBOX", L"", x, y, dx, 290, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, normal);
        SendMessageW(c, CB_SETITEMHEIGHT, WPARAM(-1), 21);
        SendMessageW(c, CB_SETDROPPEDWIDTH, std::max(dx, 240), 0);
    }
};

enum Widget {
    undo = 6300, redo, restore_defaults, clear_map, disable_mode, check, apply,
    inspect_tool, place_tool, ore_tool, move_tool, erase_tool, fit_map,
    owner_box, amount, update_deposit, map_entries, find_entry, delete_entry,
    player_name, player_credits, ai_name, ai_credits, fog_box, radius, attack_group,
    type_box, add_type, copy_type, remove_type, type_name, role_box, faction_box,
    cost, ticks, hp, speed, range, damage, cooldown, power, producer, prerequisite, recipe_note,
    update_fields, blank_setup, edit_profile, edit_goal
};
constexpr const wchar_t* roles[]{
    L"Headquarters", L"Generator", L"Refinery", L"Factory", L"Harvester", L"Fighter", L"Turret"
};
static_assert(unsigned(rts::Role::turret) + 1 == std::size(roles));
constexpr int no_index = -1;
template<typename T> bool valid(const std::vector<T>& v, int i) { return i >= 0 && i < int(v.size()); }
struct Version {
    Definition definition;
    int type{}, entry{no_index};
};
struct Editor : Controls {
    const Project& project;
    Project scene;
    WorldView view;
    Camera camera;
    std::optional<Definition>& output;
    Definition definition;
    Snapshot preview;
    std::vector<Version> past, future;
    int type{}, entry{no_index}, tool{place_tool};
    bool syncing{true}, pending{}, warning{}, panning{};
    bool suggest_power{};
    POINT anchor{};
    std::optional<Cell> hover;
    std::vector<Id> producers, prerequisites;
    Text message{L"Place one headquarters per side. RTS units and ore use a separate layer from tactical placements."};
    Editor(const Project& p, const SceneLook& look, const SpriteBank& sprites, std::optional<Definition>& result)
        : project(p), scene(p), output(result), definition(result ? *result : rts::defaults(p)) {
        scene.placements.clear();
        scene.waves.clear();
        scene.mission.reset();
        scene.skirmish.reset();
        view.set_look(&look);
        view.set_sprites(&sprites);
    }
    void init() {
        SetWindowTextW(w, L"Base-building RTS   /   Switchyard Studio");
        size_dialog();
        button(undo, L"Undo", width-686, 15, 55);
        button(redo, L"Redo", width-626, 15, 55);
        button(restore_defaults, L"Defaults", width-561, 15, 78);
        button(clear_map, L"Clear map", width-478, 15, 88);
        button(disable_mode, L"Disable RTS", width-385, 15, 98);
        button(check, L"Check", width-276, 15, 65);
        button(apply, L"Apply RTS", width-205, 15, 99);
        button(IDCANCEL, L"Cancel", width-100, 15, 79);
        const int x=21, extent=right-31-x, step=(extent+5)/6;
        button(inspect_tool, L"Inspect", x, 74, step-5);
        button(place_tool, L"Place", x+step, 74, step-5);
        button(ore_tool, L"+ Ore", x+2*step, 74, step-5);
        button(move_tool, L"Move", x+3*step, 74, step-5);
        button(erase_tool, L"Erase", x+4*step, 74, step-5);
        button(fit_map, L"Fit map", x+5*step, 74, extent-5*step);
        combo(owner_box, x, 111, extent-239);
        caption(L"Ore", x+extent-229, 116, 31);
        edit(amount, x+extent-195, 111, 86, 7);
        set(amount, L"5000");
        button(update_deposit, L"Set amount", x+extent-101, 109, 101);
        map = {x, 145, x+extent, height-161};
        view.fit_map(map, project, camera);
        combo(map_entries, x, map.bottom+41, extent-140);
        button(find_entry, L"Find", x+extent-132, map.bottom+40, 57);
        button(delete_entry, L"Remove", x+extent-70, map.bottom+40, 70);
        caption(L"Right-click to inspect. Wheel to zoom. Drag with the middle button to pan.", x, map.bottom+77, extent, 37);
        forms();
        sync();
    }
    void forms() {
        const int x=right;
        caption(L"STARTING FACTIONS", x, 73, rw-126);
        caption(L"Credits", x+rw-121, 73, 120);
        for (int side=0; side<2; ++side) {
            const int y=94+31*side;
            caption(side ? L"Computer" : L"Player", x, y+4, 73);
            edit(side ? ai_name : player_name, x+73, y, rw-201, 128);
            edit(side ? ai_credits : player_credits, x+rw-121, y, 121);
        }
        const int third=(rw+7)/3;
        caption(L"Fog of war", x, 159, third-7);
        caption(L"Build radius", x+third, 159, third-7);
        caption(L"AI attack group", x+2*third, 159, third-7);
        combo(fog_box, x, 178, third-7);
        option(fog_box, L"Enabled"); option(fog_box, L"Disabled");
        edit(radius, x+third, 178, third-7);
        edit(attack_group, x+third*2, 178, rw-third*2);
        const int space = std::min(11, (height-604)/12);
        int y = 226;
        combo(type_box, x, y, rw-219);
        button(add_type, L"+ Type", x+rw-212, y-1, 67);
        button(copy_type, L"Copy", x+rw-140, y-1, 63);
        button(remove_type, L"Delete", x+rw-72, y-1, 72);
        y += 35 + space;
        caption(L"Type name", x, y, third);
        caption(L"Role", x+third, y, third);
        caption(L"Available to", x+2*third, y, third-7);
        edit(type_name, x, y+19, third-7, 128);
        combo(role_box, x+third, y+19, third-7);
        for (auto name : roles) option(role_box, name);
        combo(faction_box, x+2*third, y+19, rw-2*third);
        for (auto name : {L"Both sides", L"Player", L"Computer"}) option(faction_box, name);
        y += 52 + space;
        constexpr const wchar_t* attributes[]{L"Cost", L"Build ticks", L"Hit points", L"Speed", L"Range",
                                             L"Damage", L"Cooldown", L"Power +/-"};
        const int column = (rw+7)/4;
        for (int i=0; i<8; ++i) {
            const int left = x+(i%4)*column;
            const int top = y+(i/4)*(52+space);
            caption(attributes[i], left, top, column-7);
            edit(cost+i, left, top+19, column-7);
        }
        y += 104 + 2*space;
        const int half = (rw+8)/2;
        caption(L"Produced by", x, y, half-8);
        caption(L"Required building", x+half, y, rw-half);
        combo(producer, x, y+19, half-8);
        combo(prerequisite, x+half, y+19, rw-half);
        y += 54 + space;
        caption(L"", x, y, rw, 38, recipe_note);
        const int bottom = height-81;
        button(edit_profile,L"Model + AI",x,bottom,rw-339);
        button(edit_goal,L"Victory",x+rw-333,bottom,97);
        button(blank_setup, L"Blank RTS", x+rw-228, bottom, 97);
        button(update_fields, L"Update roster", x+rw-124, bottom, 124);
    }
    void note(Text s, bool problem=false) {
        message = std::move(s);
        warning = problem;
        RECT area{0,height-43,width,height};
        InvalidateRect(w, &area, FALSE);
    }
    bool error(const Text& reason, int id=0) {
        note(reason,true);
        if (id) SetFocus(child(id));
        return false;
    }
    bool confirm(const wchar_t* s) const {
        return MessageBoxW(w, s, L"Base-building RTS", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    }
    rts::Type* current() {
        return valid(definition.types,type) ? &definition.types[type] : nullptr;
    }
    const rts::Start* actor_at(int i) const {
        return valid(definition.starts,i) ? &definition.starts[i] : nullptr;
    }
    rts::Deposit* deposit_at(int i) {
        i -= int(definition.starts.size());
        return valid(definition.deposits,i) ? &definition.deposits[i] : nullptr;
    }
    int entry_count() const { return int(definition.starts.size()+definition.deposits.size()); }
    Cell position(int i) {
        if (auto unit = actor_at(i)) return unit->cell;
        if (auto ore = deposit_at(i)) return ore->cell;
        return {-1, -1};
    }
    int entry_at(Cell c) {
        for (int i=0; i<entry_count(); ++i) if (position(i)==c) return i;
        return no_index;
    }
    static Text title_of(const rts::Type& t) { return L"#"+num(t.id)+L"   "+wide(t.name); }
    Text description(int i) {
        if (auto unit=actor_at(i)) {
            auto t = rts::find_type(definition,unit->type);
            return Text(unit->side==rts::human ? L"Player" : L"AI") + L"   /   " +
                   (t ? wide(t->name) : L"Unknown type") + L"   "+coordinate(unit->cell);
        }
        if (auto ore=deposit_at(i)) return L"Ore   /   "+num(ore->amount)+L"   "+coordinate(ore->cell);
        return L"No starting objects";
    }
    void history_buttons() const {
        enabled(undo, pending || !past.empty());
        enabled(redo,!pending && !future.empty());
    }
    void remember() {
        if (past.size() >= 48) past.erase(past.begin());
        past.push_back({definition,type,entry});
        future.clear();
        history_buttons();
    }
    void travel(bool reverse) {
        if (pending) {
            sync();
            note(L"Discarded pending field edits.");
            return;
        }
        auto& src = reverse ? past : future;
        auto& dst = reverse ? future : past;
        if (src.empty()) return;
        dst.push_back({std::move(definition),type,entry});
        auto& version=src.back();
        definition=std::move(version.definition);
        type=version.type;
        entry=version.entry;
        src.pop_back();
        sync();
        note(reverse ? L"Edit undone." : L"Edit restored.");
    }
    static Id selected_id(const std::vector<Id>& values, int index) {
        return valid(values,index) ? values[index] : 0;
    }
    void populate_recipe(rts::Role role, Id source, Id prerequisite_id) {
        const bool mobile = rts::mobile(role);
        enabled(speed, mobile);
        enabled(producer, mobile);
        producers = {0};
        prerequisites = {0};
        clear(producer);
        clear(prerequisite);
        option(producer, mobile ? L"Choose factory" : L"Construction menu");
        option(prerequisite, L"No extra requirement");
        int source_index=0, needed_index=0;
        Text products;
        for (const auto& t : definition.types) {
            if (current() && current()->id == t.id) continue;
            if (current() && t.producer == current()->id) {
                if (!products.empty()) products+=L", ";
                products+=wide(t.name);
            }
            if (rts::mobile(t.role)) continue;
            option(prerequisite,title_of(t));
            if (t.id == prerequisite_id) needed_index=int(prerequisites.size());
            prerequisites.push_back(t.id);
            if (mobile && t.role == rts::Role::factory) {
                option(producer,title_of(t));
                if (t.id == source) source_index=int(producers.size());
                producers.push_back(t.id);
            }
        }
        select(producer,source_index);
        select(prerequisite,needed_index);
        using enum rts::Role;
        Text help = L"Positive power supplies the base. Negative power consumes it.";
        if (mobile) help = L"Choose the factory producing this unit. Fighters need positive range, damage and cooldown.";
        if (role == factory) help = products.empty() ? L"No products yet. Select a mobile type and set Produced by to this factory."
                                                     : L"Products   /   "+products;
        if (role == headquarters) help = L"Each side needs a starting headquarters. Pick the side above the map and click Place.";
        if (role == turret) help = L"Set range in cells and cooldown in ticks. Negative power makes a turret depend on supply.";
        set(recipe_note,help);
    }
    void sync() {
        syncing = true;
        pending = false;
        suggest_power = false;
        int side=std::max(0,pick(owner_box));
        clear(owner_box);
        for (int i=0; i<2; ++i) {
            const auto& f=definition.factions[i];
            set(i ? ai_name : player_name,wide(f.name));
            set(i ? ai_credits : player_credits,num(f.credits));
            option(owner_box,Text(i ? L"AI   /   " : L"Player   /   ")+wide(f.name));
        }
        select(owner_box, side);
        select(fog_box,definition.fog ? 0 : 1);
        set(radius,num(definition.build_radius));
        set(attack_group,num(definition.attack_group));
        const auto count = int(definition.types.size());
        type = count ? std::clamp(type,0,count-1) : no_index;
        clear(type_box);
        for (const auto& t : definition.types) option(type_box,title_of(t));
        select(type_box,type);
        for (int id=type_name; id<=prerequisite; ++id) enabled(id,count>0);
        enabled(add_type,count<rts::max_types);
        enabled(copy_type,count>0 && count<rts::max_types);
        enabled(remove_type,count>1);
        enabled(edit_profile,count>0);
        enabled(place_tool,count>0);
        if (const auto* t=current()) {
            set(type_name,wide(t->name));
            select(role_box,int(t->role));
            select(faction_box,t->faction+1);
            int i=cost;
            for (int n : {t->cost,t->ticks,t->hp,t->speed,t->range,t->damage,t->cooldown,t->power}) set(i++,num(n));
            populate_recipe(t->role,t->producer,t->prerequisite);
        } else {
            set(type_name,L"");
            select(role_box,-1);
            select(faction_box,-1);
            for (int id=cost; id<=power; ++id) set(id,L"");
            clear(producer);
            clear(prerequisite);
            set(recipe_note,L"Choose + Type to create a headquarters. Then add buildings, factories and units.");
        }
        clear(map_entries);
        for (int i=0; i<entry_count(); ++i) option(map_entries,description(i));
        if (!entry_count()) option(map_entries,L"No starting objects");
        enabled(map_entries,entry_count()!=0);
        preview = rts_preview(definition);
        std::erase_if(preview.units,[&](const Unit& u){ return !scene.contains(u.cell); });
        // The underlying renderer normally looks up tactical statistics by
        // sprite role. Preview the actual selected type's range instead.
        if (auto* t=current()) scene.actor_stats[std::size_t(rts_actor(*t,side))].range=t->range;
        highlight(entry);
        history_buttons();
        syncing = false;
        InvalidateRect(w,nullptr,FALSE);
    }
    void highlight(int index, bool read_ore = false) {
        entry = index >= 0 && index < entry_count() ? index : no_index;
        select(map_entries,entry_count() ? entry : 0);
        enabled(find_entry,entry >= 0);
        enabled(delete_entry,entry >= 0);
        enabled(move_tool,entry >= 0);
        auto* ore=deposit_at(entry);
        enabled(update_deposit,ore != nullptr);
        if (ore && read_ore) set(amount,num(ore->amount));
        if (entry < 0 && tool == move_tool) tool = inspect_tool;
        if (auto* a=actor_at(entry)) {
            if (auto* t=rts::find_type(definition,a->type))
                scene.actor_stats[std::size_t(rts_actor(*t,a->side))].range=t->range;
        }
        repaint_map();
    }
    void repaint_map() const {
        RECT r{map.left,map.top,map.right,map.bottom+38};
        InvalidateRect(w,&r,FALSE);
    }
    void change_tool(int id) {
        if (tool!=id) {
            InvalidateRect(child(tool),nullptr,FALSE);
            tool=id;
            InvalidateRect(child(tool),nullptr,FALSE);
        }
        repaint_map();
    }
    bool number(int id, const wchar_t* label, int lo, int hi, int& result) {
        const auto value = get(id);
        int v{};
        auto parsed = std::from_chars(value.data(),value.data()+value.size(),v);
        if (parsed.ec != std::errc() || parsed.ptr != value.data()+value.size() || v<lo || v>hi)
            return error(Text(label)+L" must be between "+num(lo)+L" and "+num(hi)+L".",id);
        result = v;
        return true;
    }
    bool flush() {
        if (!pending) return true;
        auto next=definition;
        for (int i=0; i<2; ++i) {
            const int field = i ? ai_name : player_name;
            auto& f=next.factions[i];
            f.name=get(field);
            if (f.name.find_first_not_of(" \t")==std::string::npos)
                return error(L"Enter a name for both factions.",field);
            if (!number(i ? ai_credits : player_credits,L"Starting credits",0,1000000,f.credits)) return false;
        }
        next.fog=pick(fog_box)==0;
        if (!number(radius,L"Build radius",1,64,next.build_radius) ||
            !number(attack_group,L"AI attack group",1,32,next.attack_group)) return false;
        if (valid(next.types,type)) {
            auto& t=next.types[type];
            t.name=get(type_name);
            if (t.name.find_first_not_of(" \t")==std::string::npos) return error(L"Enter a type name.",type_name);
            t.role = rts::Role(pick(role_box));
            t.faction=pick(faction_box)-1;
            bool mobile=rts::mobile(t.role);
            t.producer=mobile ? selected_id(producers,pick(producer)) : 0;
            t.prerequisite=selected_id(prerequisites,pick(prerequisite));
            if (!number(cost,L"Cost",0,100000,t.cost) || !number(ticks,L"Build ticks",1,12000,t.ticks) ||
                !number(hp,L"Hit points",1,10000,t.hp) || !number(speed,L"Speed",mobile ? 1 : 0,mobile ? 128 : 0,t.speed) ||
                !number(range,L"Range",0,24,t.range) || !number(damage,L"Damage",0,500,t.damage) ||
                !number(cooldown,L"Cooldown",0,1200,t.cooldown) || !number(power,L"Power",-1000,1000,t.power)) return false;
            if ((t.role==rts::Role::fighter || t.role==rts::Role::turret) && (!t.range || !t.damage || !t.cooldown))
                return error(L"Fighters and turrets need positive range, damage and cooldown.",range);
            if ((t.range || t.damage || t.cooldown) && (!t.range || !t.damage || !t.cooldown))
                return error(L"Give all three weapon fields positive values or use three zeroes to remove the weapon.",range);
            if (t.faction!=-1 && std::ranges::any_of(next.starts,[&](const auto& a) {
                    return a.type == t.id && a.side != t.faction;
                })) return error(L"This type is already placed on the other side. Restore Both sides, then remove those starts.", faction_box);
            for (const auto& item:next.types) {
                if (t.role!=rts::Role::factory && item.producer==t.id)
                    return error(L"Keep this factory until you change Produced by for "+wide(item.name)+L".",role_box);
                if (mobile && item.prerequisite==t.id)
                    return error(L"Keep this building until you change the requirement for "+wide(item.name)+L".",role_box);
            }
        }
        if (!(next==definition)) {
            remember();
            definition=std::move(next);
        }
        sync();
        return true;
    }
    void change_role() {
        const auto role=rts::Role(pick(role_box));
        if (suggest_power) {
            // A fresh type starts as a generator. Its output should not follow
            // it onto a tank or factory. Preserve manually entered values.
            int value=0;
            switch (role) {
            case rts::Role::headquarters: value=10; break;
            case rts::Role::generator: value=50; break;
            case rts::Role::refinery: value=-10; break;
            case rts::Role::factory: value=-20; break;
            case rts::Role::turret: value=-15; break;
            default: break;
            }
            set(power,num(value));
            suggest_power=true;
        }
        const bool was_mobile=IsWindowEnabled(child(speed))!=FALSE;
        const bool mobile=rts::mobile(role);
        auto old_producer=selected_id(producers,pick(producer));
        auto old_prerequisite=selected_id(prerequisites,pick(prerequisite));
        if (was_mobile!=mobile) set(speed,mobile ? L"20" : L"0");
        if (role==rts::Role::fighter || role==rts::Role::turret) {
            if (get(damage)=="0" && get(range)=="0" && get(cooldown)=="0") {
                set(range,L"5"); set(damage,L"14"); set(cooldown,L"18");
            }
        } else {
            set(range,L"0"); set(damage,L"0"); set(cooldown,L"0");
        }
        populate_recipe(role,old_producer,old_prerequisite);
        if (mobile && producers.size()>1 && !old_producer) select(producer,1);
    }
    void insert_type(bool copy) {
        if (definition.types.size()>=rts::max_types || (copy && !current())) return;
        Id id=1;
        while (rts::find_type(definition,id)) ++id;
        rts::Type t=copy ? *current() : definition.types.empty() ?
                    rts::Type{id,"",rts::Role::headquarters,0,1,1150,0,0,0,0,10} :
                    rts::Type{id,"",rts::Role::generator,250,80,350,0,0,0,0,50};
        t.id=id;
        t.name=copy ? "Copy "+std::to_string(id) : "New type "+std::to_string(id);
        remember();
        type=int(definition.types.size());
        definition.types.push_back(std::move(t));
        sync();
        suggest_power=!copy;
        SetFocus(child(type_name));
        SendDlgItemMessageW(w,type_name,EM_SETSEL,0,-1);
        note(L"Set the role, faction and production requirements. Update roster or select a different type to keep the changes.");
    }
    void erase_type() {
        auto* t=current();
        if (!t || definition.types.size()<2) return;
        for (const auto& unit:definition.starts) if (unit.type==t->id) {
            error(L"Remove the "+wide(t->name)+L" at "+coordinate(unit.cell)+L" first."); return;
        }
        for (const auto& other:definition.types) if (other.producer==t->id || other.prerequisite==t->id) {
            error(L"Change the production requirements of "+wide(other.name)+L" before deleting this type."); return;
        }
        remember();
        definition.types.erase(definition.types.begin()+type);
        sync();
        note(L"Removed the roster type. Use Undo to restore it.");
    }
    void remove(int i) {
        if (i<0 || i>=entry_count()) return;
        const auto name=description(i);
        remember();
        if (actor_at(i)) definition.starts.erase(definition.starts.begin()+i);
        else definition.deposits.erase(definition.deposits.begin()+(i-int(definition.starts.size())));
        entry=no_index;
        sync();
        note(L"Removed   /   "+name);
    }
    void inspect(int index) {
        if (!flush()) return;
        if (auto a=actor_at(index)) {
            auto it=std::ranges::find(definition.types,a->type,&rts::Type::id);
            if (it!=definition.types.end()) {
                type=int(it-definition.types.begin());
                select(owner_box,a->side);
                sync();
            }
        }
        highlight(index,true);
        if (entry>=0) note(L"Selected   /   "+description(entry));
        else note(L"Select a building, unit or ore deposit.");
    }
    bool valid_ground(Cell c) {
        if(!scene.contains(c))return false;
        auto* t=tool==place_tool ? current() : tool==move_tool&&actor_at(entry) ? rts::find_type(definition,actor_at(entry)->type):nullptr;
        int spec=t?t->behavior:0;
        return rts::is_air(spec)||rts::is_amphibious(spec)||rts::is_naval(spec)==(scene.terrain[scene.index(c)].tile==Tile::water);
    }
    bool clear_site(Cell c) {
        if (!valid_ground(c))
            return error(L"Place ships on water and ground assets on land.");
        if (entry_at(c)>=0) return error(L"This cell is occupied. Move or remove the existing object first.");
        return true;
    }
    void place(Cell c) {
        if (!flush() || !clear_site(c)) return;
        if (tool==place_tool) {
            auto t=current();
            if (!t) { error(L"Create a type first."); return; }
            if (definition.starts.size()>=rts::max_starts) { error(L"Use up to 512 starting units and buildings."); return; }
            const int owner=pick(owner_box);
            if (t->faction!=-1 && t->faction!=owner) { error(L"Choose the faction that owns this type.",owner_box); return; }
            remember();
            entry=int(definition.starts.size());
            definition.starts.push_back({owner,t->id,c});
        } else if (tool==ore_tool) {
            if (definition.deposits.size()>=rts::max_deposits) { error(L"Use up to 1024 deposits."); return; }
            int quantity{};
            if (!number(amount,L"Ore",1,1000000,quantity)) return;
            remember();
            entry=entry_count();
            definition.deposits.push_back({c,quantity});
        } else if (tool==move_tool && entry>=0 && entry<entry_count()) {
            remember();
            if (auto ore=deposit_at(entry)) ore->cell=c;
            else definition.starts[entry].cell=c;
        } else return;
        sync();
        note(Text(tool==move_tool ? L"Moved   /   " : L"Placed   /   ")+description(entry));
    }
    void map_click(POINT p, bool inspect_only) {
        if (view.center_from_map(map,scene,camera,p)) { repaint_map(); return; }
        hover=view.pick(map,scene,camera,p);
        if (inspect_only || tool==inspect_tool || tool==erase_tool) {
            int i=hover ? entry_at(*hover) : no_index;
            if (i<0) {
                const auto actor=view.pick_unit(map,scene,&preview,camera,p);
                if (actor>0 && actor<=definition.starts.size()) i=int(actor)-1;
            }
            if (inspect_only || tool==inspect_tool) {
                change_tool(inspect_tool);
                inspect(i);
            } else if (i>=0 && flush()) remove(i);
        } else if (hover) place(*hover);
    }
    bool mouse(UINT msg, WPARAM wp, LPARAM lp) {
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if (msg==WM_MOUSEWHEEL) ScreenToClient(w,&p);
        const bool inside=PtInRect(&map,p)!=FALSE;
        if (msg==WM_CANCELMODE || msg==WM_CAPTURECHANGED || msg==WM_MBUTTONUP) {
            if (!panning) return false;
            panning=false;
            if (GetCapture()==w) ReleaseCapture();
            return true;
        }
        if (msg==WM_MOUSEMOVE) {
            if (panning) {
                camera.pan_x=std::clamp<int>(camera.pan_x+p.x-anchor.x,-50000,50000);
                camera.pan_y=std::clamp<int>(camera.pan_y+p.y-anchor.y,-50000,50000);
                anchor=p;
            }
            auto next=view.pick(map,scene,camera,p);
            if (panning || next!=hover) { hover=next; repaint_map(); }
            return inside || panning;
        }
        if (!inside) return false;
        if (msg==WM_MBUTTONDOWN) { panning=true; anchor=p; SetCapture(w); }
        if (msg==WM_MOUSEWHEEL) {
            view.zoom_at(map,scene,camera,p,GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA);
            hover=view.pick(map,scene,camera,p);
            repaint_map();
        }
        if (!panning && (msg==WM_LBUTTONDOWN || msg==WM_RBUTTONDOWN)) map_click(p,msg==WM_RBUTTONDOWN);
        return true;
    }
    void commit(bool close) {
        if (!flush()) return;
        std::string reason;
        if (!rts::validate(project,definition,reason)) { error(wide(reason)); return; }
        if (close) {
            output=definition;
            EndDialog(w,IDOK);
        } else note(L"Valid RTS layout.   "+num(definition.types.size())+L" types    /    "+
                    num(definition.starts.size())+L" starts    /    "+num(definition.deposits.size())+L" ore deposits");
    }
    void cancel() {
        if (pending || (output ? *output!=definition : !past.empty())) {
            if (!confirm(L"Discard your RTS edits?")) return;
        }
        EndDialog(w,IDCANCEL);
    }
    void command(int id, int code) {
        if (syncing) return;
        if (id==power && code==EN_CHANGE) suggest_power=false;
        if ((code==EN_CHANGE && id!=amount) || (code==CBN_SELCHANGE && id>=fog_box && id<=prerequisite && id!=type_box)) {
            pending=true;
            if (id==role_box) change_role();
            history_buttons();
            return;
        }
        if (code==CBN_SELCHANGE) {
            if (id==type_box) {
                int chosen=pick(id);
                if (!valid(definition.types,chosen) || !flush()) { select(id,type); return; }
                type=chosen;
                if (current()->faction>=0) select(owner_box,current()->faction);
                change_tool(place_tool);
                sync();
                note(L"Click a free land cell to place "+wide(current()->name)+L".");
            } else if (id==map_entries) {
                int chosen=pick(id);
                if (!flush()) { select(id,entry); return; }
                change_tool(inspect_tool);
                inspect(chosen);
            } else if (id==owner_box) {
                change_tool(place_tool);
                note(L"Place the selected type for "+wide(definition.factions[pick(id)].name)+L".");
            }
            return;
        }
        if (code!=BN_CLICKED) return;
        switch (id) {
        case IDCANCEL: cancel(); return;
        case undo: case redo: travel(id==undo); return;
        case check: case apply: commit(id==apply); return;
        case IDOK: case update_fields:
            if (flush()) note(L"Roster updated in the draft. Choose Apply RTS to keep it in Studio.");
            return;
        case disable_mode:
            if (confirm(L"Remove the base-building setup and use the tactical map again?")) {
                output.reset(); EndDialog(w,IDOK);
            }
            return;
        case restore_defaults:
            if (!confirm(L"Replace this roster, factions and layout with the default RTS setup?")) return;
            remember(); definition=rts::defaults(project); type=0; entry=no_index;
            change_tool(place_tool); sync();
            note(L"Loaded default bases, roster and ore. Undo restores the previous setup.");
            return;
        case blank_setup:
            if (!confirm(L"Clear the entire RTS roster, starting forces and deposits? Terrain and faction settings stay unchanged.")) return;
            if (!flush()) return;
            remember(); definition.types.clear(); definition.starts.clear(); definition.deposits.clear();
            type=entry=no_index; change_tool(inspect_tool); sync();
            note(L"Choose + Type to create a new command center, then place one for each side.");
            return;
        case fit_map:
            view.fit_map(map,scene,camera); repaint_map(); return;
        case find_entry:
            if (scene.contains(position(entry))) {
                camera={};
                view.center_cell(map,scene,camera,position(entry));
                repaint_map();
            }
            return;
        default: break;
        }
        if (!flush()) return;
        switch (id) {
        case clear_map:
            if (!entry_count() || !confirm(L"Remove all RTS starts and ore? The type roster, factions and terrain stay unchanged.")) break;
            remember(); definition.starts.clear(); definition.deposits.clear(); entry=no_index;
            change_tool(place_tool); sync();
            note(L"Layout cleared. Place at least one headquarters for each side.");
            break;
        case inspect_tool: case place_tool: case ore_tool: case move_tool: case erase_tool:
            change_tool(id);
            note(id==inspect_tool ? L"Click a starting unit, building or deposit to inspect it." :
                 id==ore_tool ? L"Enter an ore amount, then click free land cells to add deposits." :
                 id==move_tool ? L"Click a free land cell to move the selected object." :
                 id==erase_tool ? L"Click an object to remove it. Undo restores the last removal." :
                 L"Choose a faction and type, then click a free land cell.");
            break;
        case delete_entry: remove(entry); break;
        case update_deposit:
            if (auto ore=deposit_at(entry)) {
                int quantity{};
                if (number(amount,L"Ore",1,1000000,quantity) && ore->amount!=quantity) {
                    remember(); ore->amount=quantity; sync();
                    note(L"Updated   /   "+description(entry));
                }
            }
            break;
        case edit_profile: {
            if(!flush()||!current())return;
            auto draft=*current();
            if(edit_loadout(w,draft)&&draft!=*current()){
                remember();*current()=std::move(draft);sync();note(L"Model and behavior updated. Apply RTS to keep the changes.");
            }
            break;
        }
        case edit_goal: {
            if(!flush())return;
            auto draft=definition;
            if(edit_objective(w,project,draft)&&draft.goal!=definition.goal){
                remember();definition.goal=draft.goal;sync();note(L"Objective updated. One second is 20 ticks.");
            }
            break;
        }
        case add_type: case copy_type: insert_type(id==copy_type); break;
        case remove_type: erase_type(); break;
        default: break;
        }
    }
    void paint_button(const DRAWITEMSTRUCT& draw) const {
        bool disabled=draw.itemState&ODS_DISABLED, primary=draw.CtlID==apply;
        bool active=draw.CtlID==UINT(tool);
        auto r=draw.rcItem;
        rect(draw.hDC,r,disabled ? panel : draw.itemState&ODS_SELECTED ? edge : primary ? accent : active ? selected : surface);
        rect(draw.hDC,r,active || primary ? accent : edge,true);
        if (draw.itemState&ODS_FOCUS) {
            InflateRect(&r,-2,-2);
            rect(draw.hDC,r,gold,true);
        }
        line(draw.hDC,r,button_font,disabled ? subtle : primary ? ground : active ? accent : white,read_title(draw.hwndItem),true);
    }
    void paint() {
        PAINTSTRUCT ps{};
        auto out=BeginPaint(w,&ps);
        auto dc=CreateCompatibleDC(out);
        auto image=CreateCompatibleBitmap(out,width,height);
        auto old=SelectObject(dc,image);
        rect(dc,{0,0,width,height},ground);
        rect(dc,{10,63,right-20,height-43},panel);
        rect(dc,{right-11,63,width-10,213},panel);
        rect(dc,{right-11,217,width-10,height-43},panel);
        line(dc,{20,4,width-690,34},title,white,L"Base-building RTS");
        line(dc,{21,32,width-690,54},small,accent,wide(project.title)+L"    /    "+num(project.width)+L" × "+num(project.height));
        RECT clip{};
        if (IntersectRect(&clip,&ps.rcPaint,&map)) {
            Snapshot empty; view.draw(dc,map,scene,&empty,camera,hover,0,false,false);
            draw_rts_overlay(dc,map,scene,definition,view,camera);
            if (entry>=0) view.draw_brush_outline(dc,map,scene,camera,position(entry),position(entry),true);
            if (hover && (tool==ore_tool || tool==place_tool || tool==move_tool))
                view.draw_brush_outline(dc,map,scene,camera,*hover,*hover,true,
                                        !valid_ground(*hover) || entry_at(*hover)>=0);
        }
        Text hint;
        if (tool==place_tool && current()) hint=Text(pick(owner_box)==1 ? L"AI" : L"Player")+L"   /   "+wide(current()->name);
        else if (tool==ore_tool) hint=L"Ore deposits   /   "+num(definition.deposits.size());
        else if (tool==move_tool) hint=L"Move   /   "+description(entry);
        else hint=num(definition.starts.size())+L" starts   /   "+num(definition.deposits.size())+L" ore deposits";
        line(dc,{map.left,map.bottom+4,map.right-85,map.bottom+34},button_font,tool==ore_tool ? gold : accent,hint);
        if (hover) line(dc,{map.right-82,map.bottom+4,map.right,map.bottom+34},small,white,coordinate(*hover),true);
        rect(dc,{20,height-32,23,height-12},warning ? rose : accent);
        line(dc,{34,height-39,width-15,height-4},normal,warning ? rose : subtle,message);
        BitBlt(out,0,0,width,height,dc,0,0,SRCCOPY);
        SelectObject(dc,old);
        DeleteObject(image);
        DeleteDC(dc);
        EndPaint(w,&ps);
    }
};

INT_PTR CALLBACK dialog_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto* editor=reinterpret_cast<Editor*>(GetWindowLongPtrW(w,DWLP_USER));
    try {
        if (msg==WM_INITDIALOG) {
            SetWindowLongPtrW(w,DWLP_USER,lp);
            editor=reinterpret_cast<Editor*>(lp);
            editor->w=w;
            editor->init();
            SetFocus(editor->child(type_box));
            return FALSE;
        }
        if (!editor) return FALSE;
        switch (msg) {
        case WM_COMMAND: editor->command(LOWORD(wp),HIWORD(wp)); return TRUE;
        case WM_CLOSE: editor->cancel(); return TRUE;
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT: editor->paint(); return TRUE;
        case WM_DRAWITEM:
            editor->paint_button(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
            return TRUE;
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
            const auto dc=reinterpret_cast<HDC>(wp);
            const bool label=msg==WM_CTLCOLORSTATIC;
            SetTextColor(dc,label ? subtle : white);
            SetBkColor(dc,label ? panel : well);
            return reinterpret_cast<INT_PTR>(label ? editor->background : editor->input);
        }
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        case WM_MOUSEMOVE: case WM_MOUSEWHEEL: case WM_CANCELMODE: case WM_CAPTURECHANGED:
            return editor->mouse(msg,wp,lp) ? TRUE : FALSE;
        default: break;
        }
    } catch (const std::exception& e) {
        MessageBoxW(w,wide(e.what()).c_str(),L"Base-building RTS",MB_ICONERROR);
        EndDialog(w,IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
} // namespace sy::rts_ui

namespace sy {
bool edit_rts(HWND owner, const Project& project, const SceneLook& look,
              const SpriteBank& sprites, std::optional<rts::Definition>& output) {
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog{};
        WORD menu{}, cls{}, title{};
    } skin;
    skin.dialog.style=WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | WS_CLIPCHILDREN;
    skin.dialog.cx=460;
    skin.dialog.cy=302;
    rts_ui::Editor editor(project,look,sprites,output);
    auto code=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&skin.dialog,owner,rts_ui::dialog_proc,
                                      reinterpret_cast<LPARAM>(&editor));
    if (code==-1) MessageBoxW(owner,L"Could not open the base-building editor.",L"Switchyard Studio",MB_ICONERROR);
    return code==IDOK;
}
} // namespace sy
