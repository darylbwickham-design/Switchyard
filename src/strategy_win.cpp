#include "strategy_win.hpp"

#include <algorithm>
#include <chrono>
#include <commdlg.h>
#include <cwchar>
#include <iterator>

namespace sy::strategy {
namespace {

using Clock = std::chrono::steady_clock;
constexpr int width = 980, height = 624;
constexpr COLORREF background = RGB(17, 26, 30);
constexpr COLORREF panel = RGB(29, 43, 48);
constexpr COLORREF line = RGB(57, 75, 78);
constexpr COLORREF ink = RGB(233, 235, 215);
constexpr COLORREF dim = RGB(157, 181, 180);
constexpr COLORREF amber = RGB(246, 190, 99);
constexpr COLORREF cyan = RGB(126, 211, 208);
constexpr COLORREF warning = RGB(253, 150, 124);

enum Widget {
    role = 631, play, single, restart, speed, open_source, back, forward,
    assets, products, destinations, deposits, build, dispatch, collect, capture, halt, refund
};

std::wstring wide(std::string_view value) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(n), L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), n);
    return result;
}

std::wstring number(auto value) { return std::to_wstring(value); }

void fill(HDC dc, int x, int y, int w, int h, COLORREF color) {
    RECT box{x, y, x+w, y+h};
    SetDCBrushColor(dc, color);
    FillRect(dc, &box, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void text(HDC dc, int x, int y, int w, const std::wstring& s, COLORREF color = ink, int h = 21) {
    RECT box{x, y, x+w, y+h};
    SetTextColor(dc, color);
    DrawTextW(dc, s.c_str(), static_cast<int>(s.size()), &box,
              DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS | DT_SINGLELINE | DT_NOPREFIX);
}

void bar(HDC dc, int x, int y, int w, int current, int total, COLORREF tint) {
    fill(dc, x, y, w, 5, line);
    if (total > 0) fill(dc, x, y, static_cast<int>(static_cast<long long>(w) * current / total), 5, tint);
}

// Small sector icons use fixed integer coordinates so they stay sharp.
void sector_icon(HDC dc, int x, int y, COLORREF tint, bool industrial) {
    const auto old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
    const auto poly = [&](COLORREF color, std::initializer_list<POINT> points) {
        SetDCBrushColor(dc, color);
        Polygon(dc, points.begin(), static_cast<int>(points.size()));
    };
    POINT previous{};
    SetViewportOrgEx(dc, x, y, &previous);
    poly(RGB(48, 65, 67), {{0,45},{40,25},{80,45},{40,65}});
    poly(RGB(41, 54, 59), {{0,45},{40,65},{40,72},{0,52}});
    poly(RGB(24, 34, 39), {{40,65},{80,45},{80,52},{40,72}});
    if (industrial) {
        poly(RGB(101,122,123), {{10,31},{40,16},{68,30},{38,45}});
        poly(RGB(50,69,74), {{10,31},{38,45},{38,57},{10,43}});
        poly(RGB(34,48,54), {{38,45},{68,30},{68,42},{38,57}});
        for (int i = 0; i < 4; ++i) fill(dc, 41+i*6, 47-i*3, 3, 4, tint);
        for (int i = 0; i < 2; ++i) {
            fill(dc, 26+i*12, 4+i*4, 8, 28, RGB(57,78,81));
            fill(dc, 26+i*12, 4+i*4, 3, 28, RGB(114,133,128));
            fill(dc, 25+i*12, 4+i*4, 10, 3, tint);
        }
    } else {
        poly(RGB(95,111,111), {{6,44},{31,16},{55,47},{34,57}});
        poly(RGB(56,72,78), {{31,16},{62,30},{73,43},{55,47}});
        poly(RGB(133,147,145), {{19,29},{31,16},{41,29},{32,26}});
        fill(dc, 57, 8, 2, 35, dim);
        poly(tint, {{59,8},{74,12},{59,18}});
    }
    SetViewportOrgEx(dc, previous.x, previous.y, nullptr);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
}

struct Lab {
    explicit Lab(const Definition& d, bool can_open) : world(d), editor(can_open) {}
    ~Lab() {
        if (font) DeleteObject(font);
        if (headline) DeleteObject(headline);
        if (mono) DeleteObject(mono);
    }
    StrategyWorld world;
    bool editor{};
    HWND window{};
    HFONT font{}, headline{}, mono{};
    PlayerId human;
    EntityId selected;
    std::uint32_t sequence{};
    bool paused{true};
    int multiplier{1}, page{};
    std::wstring status;
    bool negative{};
    Clock::time_point last{};
    Clock::duration carry{};
    std::map<int, std::vector<Order>> scripts;

    const Definition& data() const { return world.definition(); }
    const Snapshot& state() const { return world.snapshot(); }
    HWND item(int id) const { return GetDlgItem(window, id); }
    void enable(int id, bool yes) { EnableWindow(item(id), yes ? TRUE : FALSE); }
    std::wstring player(PlayerId id) const {
        return id.value ? wide(data().players.at(id).name) : L"Neutral";
    }
    std::wstring region(RegionId id) const { return wide(data().regions.at(id).name); }
    std::wstring product(PrototypeId id) const { return wide(data().prototypes.at(id).name); }
    std::wstring inventory(const Inventory& stock) const {
        std::wstring result;
        for (auto [r, amount] : stock) {
            if (!result.empty()) result += L"    ";
            result += number(amount) + L" " + wide(data().resources.at(r).name);
        }
        return result;
    }
    const Asset* actor() const {
        auto found = state().assets.find(selected);
        return found == state().assets.end() ? nullptr : &found->second;
    }
    void note(std::wstring message, bool failed = false) {
        status = std::move(message);
        negative = failed;
    }
    void add(int id, const std::wstring& label, std::uint32_t key) {
        const bool list = id == assets;
        const auto index = SendDlgItemMessageW(window, id, list ? LB_ADDSTRING : CB_ADDSTRING, 0,
                                                reinterpret_cast<LPARAM>(label.c_str()));
        if (index < 0) return;
        SendDlgItemMessageW(window, id, list ? LB_SETITEMDATA : CB_SETITEMDATA, index, key);
        if (!index || (list && key == selected.value) || (id == role && human.value == key))
            SendDlgItemMessageW(window, id, list ? LB_SETCURSEL : CB_SETCURSEL, index, 0);
    }
    std::uint32_t choice(int id) const {
        const bool list = id == assets;
        const auto index = SendDlgItemMessageW(window, id, list ? LB_GETCURSEL : CB_GETCURSEL, 0, 0);
        if (index < 0) return 0;
        const auto value = SendDlgItemMessageW(window, id, list ? LB_GETITEMDATA : CB_GETITEMDATA, index, 0);
        return value > 0 ? static_cast<std::uint32_t>(value) : 0;
    }
    void init(HWND hwnd);
    void reset(const Definition& d, PlayerId role_id);
    void update();
    void refresh_assets();
    void choices();
    void advance();
    void command(int id, int notification);
    void paint(HDC dc);
    void sector(HDC dc, int x, RegionId id) const;
    void tick();
    void rival_order(Order order);
    void open();
};

void Lab::init(HWND hwnd) {
    window = hwnd;
    RECT frame{0, 0, width, height};
    AdjustWindowRectEx(&frame, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE,
                       static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(GetParent(hwnd), MONITOR_DEFAULTTOPRIMARY), &monitor);
    const auto& work = monitor.rcWork;
    const int w = frame.right - frame.left, h = frame.bottom - frame.top;
    SetWindowPos(hwnd, nullptr, work.left + std::max<LONG>(0, (work.right - work.left - w)/2),
                 work.top + std::max<LONG>(0, (work.bottom - work.top - h)/2), w, h, SWP_NOZORDER);
    const auto face = [](int size, int weight, const wchar_t* name) {
        return CreateFontW(-size, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
    };
    font = face(15, FW_NORMAL, L"Segoe UI");
    headline = face(24, FW_SEMIBOLD, L"Segoe UI");
    mono = face(15, FW_NORMAL, L"Consolas");
    const auto widget = [&](int id, const wchar_t* type, const wchar_t* label, int x, int y, int ww, int hh,
                            DWORD style, DWORD ex = 0) {
        HWND field = CreateWindowExW(ex, type, label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, x, y, ww, hh,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        SendMessageW(field, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    };
    const auto button = [&](int id, const wchar_t* label, int x, int y, int ww) {
        widget(id, L"BUTTON", label, x, y, ww, 29, BS_PUSHBUTTON);
    };
    const auto combo = [&](int id, int x, int y, int ww) {
        widget(id, L"COMBOBOX", L"", x, y, ww, 225, CBS_DROPDOWNLIST | WS_VSCROLL);
    };
    button(play, L"Run", 480, 15, 80);
    button(single, L"Step", 566, 15, 65);
    button(speed, L"1x", 637, 15, 54);
    button(restart, L"Restart", 697, 15, 83);
    if (editor) button(open_source, L"Open…", 786, 15, 82);
    button(IDCANCEL, L"Close", 874, 15, 86);
    combo(role, 20, 57, 265);
    button(back, L"‹", 884, 90, 34);
    button(forward, L"›", 926, 90, 34);
    widget(assets, L"LISTBOX", L"", 20, 288, 342, 151, LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT, WS_EX_CLIENTEDGE);
    combo(products, 380, 289, 423);
    button(build, L"Produce", 811, 287, 149);
    combo(destinations, 380, 328, 423);
    button(dispatch, L"Dispatch", 811, 326, 149);
    combo(deposits, 380, 367, 423);
    button(collect, L"Collect", 811, 365, 149);
    button(capture, L"Capture sector", 380, 409, 187);
    button(halt, L"Stop activity", 577, 409, 181);
    button(refund, L"Cancel last build", 768, 409, 192);
    reset(data(), data().players.begin()->first);
    SetTimer(window, 1, 25, nullptr);
}

void Lab::reset(const Definition& d, PlayerId role_id) {
    world = StrategyWorld(d);
    human = role_id;
    paused = true;
    last = Clock::now();
    carry = {};
    sequence = 0;
    page = 0;
    selected = {};
    scripts.clear();
    for (const auto& order : data().scripted_orders)
        if (order.when.issuer != human) scripts[order.when.tick].push_back(order);
    const auto title = wide(data().name) + (editor ? L"  /  Strategy lab" : L"");
    SetWindowTextW(window, title.c_str());
    SendDlgItemMessageW(window, role, CB_RESETCONTENT, 0, 0);
    for (const auto& [id, p] : data().players)
        add(role, L"Play as " + wide(p.name), id.value);
    add(role, L"Watch all scripted orders", 0);
    note(human.value ? L"Choose an asset and issue an order. Run starts the clock. Change sides before the first tick."
                     : L"Spectator mode. Run or step through all authored orders.");
    refresh_assets();
    update();
}

void Lab::refresh_assets() {
    SendDlgItemMessageW(window, assets, LB_RESETCONTENT, 0, 0);
    for (const auto& [id, a] : state().assets) {
        if (human.value && a.owner != human) continue;
        auto description = L"#" + number(id.value) + L"   " + product(a.prototype) + L"   /   " +
            (a.destination.value ? L"→ " + region(a.destination) : region(a.region));
        add(assets, description, id.value);
    }
    selected = {choice(assets)};
    choices();
}

void Lab::choices() {
    for (int id : {products, destinations, deposits}) SendDlgItemMessageW(window, id, CB_RESETCONTENT, 0, 0);
    if (const auto* a = actor()) {
        const auto& type = data().prototypes.at(a->prototype);
        for (auto id : type.recipes) {
            const auto& spec = data().prototypes.at(id);
            add(products, product(id) + L"   /   " + (spec.cost.empty() ? L"Free" : inventory(spec.cost)) +
                          L"   /   " + number(spec.build_ticks) + L" ticks", id.value);
        }
        if (type.travel_ticks)
            for (const auto& [id, r] : data().regions)
                if (id != a->region) add(destinations, wide(r.name) + L"   /   " +
                                         number(type.travel_ticks) + L" ticks", id.value);
        for (const auto& [id, n] : state().nodes)
            if (n.region == a->region && type.yields.contains(n.resource) && n.remaining)
                add(deposits, L"Deposit " + number(id.value) + L"   /   " + wide(data().resources.at(n.resource).name) +
                    L"   /   +" + number(type.yields.at(n.resource)) + L" every " +
                    number(type.harvest_ticks) + L" ticks", id.value);
    }
    if (!choice(products)) add(products, L"No available recipes", 0);
    if (!choice(destinations)) add(destinations, L"Stationary or no destination", 0);
    if (!choice(deposits)) add(deposits, L"No matching deposit here", 0);
}

void Lab::update() {
    const auto* a = actor();
    const bool live = !state().objectives.completion;
    const bool own = live && a && a->owner == human;
    const bool here = own && !a->destination.value;
    const bool idle = here && a->queue.empty();
    SetDlgItemTextW(window, play, paused ? L"Run" : L"Pause");
    enable(play, live);
    enable(single, live && paused);
    enable(role, paused && state().tick == 0 && state().pending.empty());
    enable(back, page > 0);
    enable(forward, static_cast<std::size_t>((page + 1) * 3) < data().regions.size());
    enable(build, here && choice(products));
    enable(dispatch, idle && choice(destinations));
    enable(collect, idle && choice(deposits));
    enable(capture, idle && data().prototypes.at(a->prototype).can_capture &&
                    state().regions.at(a->region).owner != human);
    enable(halt, own && (a->collecting.value || a->destination.value || a->capturing));
    enable(refund, own && !a->queue.empty());
    InvalidateRect(window, nullptr, FALSE);
}

void Lab::rival_order(Order order) {
    // Human timing can change the ID of a scripted production result. Keep
    // spectators exact. In interactive mode match a missing collector by role.
    if (human.value) {
        if (auto* c = std::get_if<Collect>(&order.command)) {
            const auto& deposit = state().nodes.at(c->node);
            const auto match = [&](const Asset& a) {
                return a.owner == order.when.issuer && !a.destination.value && a.region == deposit.region &&
                       data().prototypes.at(a.prototype).yields.contains(deposit.resource);
            };
            const auto current = state().assets.find(c->actor);
            if (current == state().assets.end() || !match(current->second)) {
                for (const auto& [id, a] : state().assets)
                    if (match(a)) { c->actor = id; break; }
            }
        }
    }
    std::string error;
    if (!world.submit(order, error)) note(wide(error), true);
}

void Lab::tick() {
    if (state().objectives.completion) return;
    if (auto it = scripts.find(state().tick + 1); it != scripts.end())
        for (const auto& order : it->second) rival_order(order);
    bool rebuild = !state().pending.empty();
    const auto report = world.step();
    for (const auto& e : report.events) {
        if (e.kind == EventKind::produced) {
            rebuild = true;
            if (e.player == human) selected = e.actor;
            note(player(e.player) + L" built " + product(state().assets.at(e.actor).prototype) +
                 L" in " + region(e.region) + L".");
        } else if (e.kind == EventKind::captured || e.kind == EventKind::arrived) {
            rebuild = true;
            note(player(e.player) + (e.kind == EventKind::captured ? L" captured " : L" reached ") +
                 region(e.region) + L".");
        } else if (e.kind == EventKind::delivered && (e.player == human || !human.value)) {
            if (!state().assets.at(e.actor).collecting.value) rebuild = true;
            note(player(e.player) + L" delivered " + number(e.quantity) + L" " +
                 wide(data().resources.at(e.resource).name) + L" from " + region(e.region) + L".");
        }
    }
    for (const auto& [key, reason] : report.rejected)
        note(player(key.issuer) + L"  /  " + wide(reason), true);
    if (rebuild) refresh_assets();
    if (const auto result = state().objectives.completion) {
        paused = true;
        const auto& rules = data().objectives.milestones;
        const auto it = std::find_if(rules.begin(), rules.end(),
                                     [&](const auto& m) { return m.id == result->source; });
        note(L"Match complete at tick " + number(result->tick) +
             (it == rules.end() ? L"." : L"  /  " + wide(it->label) + L"."));
    }
}

void Lab::advance() {
    const auto now = Clock::now();
    const auto elapsed = std::min(now - last, Clock::duration(std::chrono::milliseconds(250)));
    last = now;
    if (paused) return;
    carry += elapsed * multiplier;
    constexpr auto interval = std::chrono::milliseconds(50);
    if (carry < interval) return;
    while (carry >= interval && !paused) {
        carry -= interval;
        tick();
    }
    update();
}

void Lab::open() {
    paused = true;
    update();
    wchar_t path[4096]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window;
    dialog.lpstrFilter = L"Strategy projects (*.systrategy)\0*.systrategy\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) return;
    Definition next;
    std::string error;
    if (load_strategy_file(path, next, error)) reset(next, next.players.begin()->first);
    else MessageBoxW(window, wide(error).c_str(), L"Strategy source", MB_OK | MB_ICONWARNING);
}

void Lab::command(int id, int notification) {
    if (id == IDCANCEL) { EndDialog(window, IDOK); return; }
    if (id == open_source && editor) { open(); return; }
    if (id == role && notification == CBN_SELCHANGE) {
        reset(data(), {choice(role)});
        return;
    }
    if (id == assets && notification == LBN_SELCHANGE) {
        selected = {choice(assets)};
        choices();
    } else if (id == restart) {
        reset(data(), human);
        return;
    } else if (id == play && !state().objectives.completion) {
        paused = !paused;
        last = Clock::now();
    } else if (id == single && paused) {
        tick();
    } else if (id == speed) {
        multiplier = multiplier == 1 ? 2 : multiplier == 2 ? 4 : 1;
        SetDlgItemTextW(window, speed, (number(multiplier) + L"x").c_str());
    } else if (id == back && page > 0) {
        --page;
    } else if (id == forward && static_cast<std::size_t>((page + 1) * 3) < data().regions.size()) {
        ++page;
    } else if (id >= build && id <= refund && actor() && human.value) {
        Command action;
        switch (id) {
        case build: action = Produce{selected, {choice(products)}}; break;
        case dispatch: action = Dispatch{selected, {choice(destinations)}}; break;
        case collect: action = Collect{selected, {choice(deposits)}}; break;
        case capture: action = Capture{selected}; break;
        case halt: action = Stop{selected}; break;
        case refund: action = Cancel{selected}; break;
        default: return;
        }
        std::string error;
        if (world.submit({{state().tick + 1, human, ++sequence}, action}, error))
            note(L"Order queued for tick " + number(state().tick + 1) +
                 (paused ? L". Press Run or Step to execute." : L"."));
        else note(wide(error), true);
    } else {
        return;
    }
    update();
}

void Lab::sector(HDC dc, int x, RegionId id) const {
    const auto& c = state().regions.at(id);
    const auto tint = c.contested ? warning : !c.owner.value ? dim :
                      c.owner == (human.value ? human : data().players.begin()->first) ? amber : cyan;
    int structures = 0, units = 0;
    for (const auto& [key, a] : state().assets) {
        if (a.destination.value || a.region != id) continue;
        if (data().prototypes.at(a.prototype).travel_ticks) ++units;
        else ++structures;
    }
    fill(dc, x, 126, 306, 123, panel);
    fill(dc, x, 126, 306, 3, tint);
    sector_icon(dc, x+9, 141, tint, structures != 0);
    text(dc, x+99, 135, 197, region(id), ink);
    text(dc, x+99, 158, 197, c.contested ? L"Contested" : player(c.owner), tint);
    text(dc, x+99, 182, 197, number(structures) + L" buildings    " + number(units) + L" units", dim);
    if (c.claimant.value) {
        const int total = data().regions.at(id).capture_ticks;
        text(dc, x+12, 210, 280, player(c.claimant) + L" taking control    " +
             number(c.held) + L"/" + number(total), amber);
        bar(dc, x+12, 236, 282, c.held, total, amber);
    } else {
        int count = 0;
        for (const auto& [node, deposit] : state().nodes) {
            if (deposit.region != id) continue;
            ++count;
            if (count == 1) {
                text(dc, x+12, 210, 280, wide(data().resources.at(deposit.resource).name) + L" deposit   " +
                     number(deposit.remaining) + L" left", dim);
                bar(dc, x+12, 236, 282, deposit.remaining, data().nodes.at(node).remaining, tint);
            }
        }
        if (!count) text(dc, x+12, 210, 280, L"No deposits", dim);
    }
}

void Lab::paint(HDC dc) {
    const auto& s = state();
    fill(dc, 0, 0, width, height, background);
    SetBkMode(dc, TRANSPARENT);
    auto previous = SelectObject(dc, headline);
    text(dc, 20, 10, 268, wide(data().name), amber, 34);
    SelectObject(dc, mono);
    const auto game_state = s.objectives.completion ? L"DONE" : paused ? L"PAUSED" : L"RUNNING";
    text(dc, 297, 19, 173, std::wstring(game_state) + L"   T+" + number(s.tick), dim);
    SelectObject(dc, font);
    std::wstring stocks;
    for (const auto& [id, stock] : s.inventories) {
        if (!stocks.empty()) stocks += L"     /     ";
        stocks += player(id) + L"    " + inventory(stock);
    }
    text(dc, 304, 58, 655, stocks, ink);
    const auto perspective = human.value ? human : data().players.begin()->first;
    std::wstring goal;
    for (const auto& m : data().objectives.milestones) {
        const auto* finish = std::get_if<rules::Finish>(&m.actions.back());
        if (!finish || finish->winner != perspective) continue;
        if (goal.empty()) goal = wide(m.label);
        std::wstring details;
        for (const auto& condition : m.all) {
            if (const auto* c = std::get_if<rules::Owner>(&condition); c && c->expected && c->player == perspective)
                details += L"Hold " + region(c->region) + L"    ";
            if (const auto* c = std::get_if<rules::Signal>(&condition); c && c->value && data().gates.contains(c->id)) {
                const auto& g = data().gates.at(c->id);
                details += L"Stock " + number(g.at_least) + L" " + wide(data().resources.at(g.resource).name) + L"    ";
            }
        }
        if (details.empty()) continue;
        goal = details;
        if (m.delay) goal += L"Keep for " + number(m.delay) + L" ticks  (" +
                               number(s.objectives.progress.at(m.id).held) + L"/" + number(m.delay) + L")";
        break;
    }
    text(dc, 20, 93, 850, L"OBJECTIVE    " + goal, amber);
    auto it = s.regions.begin();
    std::advance(it, page * 3);
    for (int col = 0; col < 3 && it != s.regions.end(); ++col, ++it)
        sector(dc, 20 + col*317, it->first);
    text(dc, 20, 260, 340, human.value ? L"YOUR ASSETS" : L"ALL ASSETS", dim);
    text(dc, 380, 260, 580, human.value ? L"ORDERS" : L"OBSERVING SCRIPTED ORDERS", dim);
    fill(dc, 20, 454, 940, 77, panel);
    std::wstring hint;
    if (const auto* a = actor()) {
        const auto& t = data().prototypes.at(a->prototype);
        int progress{}, total{1};
        std::wstring process = L"Standing by";
        if (!a->queue.empty()) {
            const auto& job = a->queue.front();
            total = data().prototypes.at(job.product).build_ticks;
            progress = total - job.remaining;
            process = L"Building " + product(job.product) + L"    " + number(job.remaining) +
                      L" ticks left    Queue " + number(a->queue.size()) + L"/8";
            hint = L"New assets appear in this sector. Cancel last build refunds its cost.";
        } else if (a->destination.value) {
            total = t.travel_ticks;
            progress = total - a->travel_remaining;
            process = L"Travelling to " + region(a->destination) + L"    " + number(a->travel_remaining) + L" ticks";
            hint = L"Capture after arriving. Rival carriers can stall your claim.";
        } else if (a->capturing) {
            total = data().regions.at(a->region).capture_ticks;
            progress = s.regions.at(a->region).held;
            process = s.regions.at(a->region).contested ? L"Capture contested" : L"Capturing " + region(a->region);
            hint = L"Secure the sector before starting construction.";
        } else if (a->collecting.value) {
            total = t.harvest_ticks;
            progress = total - a->harvest_remaining;
            process = L"Collecting from deposit " + number(a->collecting.value) + L"    " +
                      number(a->harvest_remaining) + L" ticks to next delivery";
            hint = t.travel_ticks ? L"Dispatch when you have enough stock to build on the ridge."
                                  : L"Keep collecting to meet your stock target.";
        } else if (t.can_capture && !s.regions.at(a->region).owner.value) {
            hint = L"Capture this neutral sector, then produce a structure here.";
        } else if (choice(deposits)) {
            hint = L"Collect automatically delivers resources every cycle. Use Dispatch to move a carrier.";
        } else if (!t.recipes.empty()) {
            hint = L"Select a recipe, then Produce. New units are selected when ready.";
        }
        text(dc, 34, 462, 900, L"#" + number(selected.value) + L"    " + wide(t.name) + L"    /    " +
             region(a->region) + L"    /    " + player(a->owner), ink);
        text(dc, 34, 487, 900, process, cyan);
        bar(dc, 34, 516, 910, progress, total, cyan);
    } else {
        text(dc, 34, 478, 910, L"No assets available for this side.", dim);
    }
    text(dc, 20, 543, 936, status, negative ? warning : ink);
    if (const auto result = s.objectives.completion) {
        SelectObject(dc, headline);
        text(dc, 20, 574, 940, result->winner.value ? player(result->winner) + L" wins" : L"Draw", amber, 32);
    } else {
        text(dc, 20, 575, 940, hint, dim);
    }
    SelectObject(dc, previous);
}

INT_PTR CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    try {
        if (message == WM_INITDIALOG) {
            SetWindowLongPtrW(window, DWLP_USER, l);
            reinterpret_cast<Lab*>(l)->init(window);
            return TRUE;
        }
        auto* lab = reinterpret_cast<Lab*>(GetWindowLongPtrW(window, DWLP_USER));
        if (!lab) return FALSE;
        switch (message) {
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC screen = BeginPaint(window, &ps);
            HDC memory = CreateCompatibleDC(screen);
            HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
            if (memory && bitmap) {
                auto old = SelectObject(memory, bitmap);
                lab->paint(memory);
                BitBlt(screen, 0, 0, width, height, memory, 0, 0, SRCCOPY);
                SelectObject(memory, old);
            } else lab->paint(screen);
            if (bitmap) DeleteObject(bitmap);
            if (memory) DeleteDC(memory);
            EndPaint(window, &ps);
            return TRUE;
        }
        case WM_TIMER: if (w == 1) lab->advance(); return TRUE;
        case WM_COMMAND: lab->command(LOWORD(w), HIWORD(w)); return TRUE;
        case WM_ACTIVATE:
            if (LOWORD(w) == WA_INACTIVE && lab->window && !lab->paused) {
                lab->paused = true;
                lab->update();
            }
            return FALSE;
        case WM_CLOSE: EndDialog(window, IDOK); return TRUE;
        case WM_DESTROY: KillTimer(window, 1); return TRUE;
        default: return FALSE;
        }
    } catch (const std::exception& problem) {
        KillTimer(window, 1);
        MessageBoxW(window, wide(problem.what()).c_str(), L"Strategy error", MB_OK | MB_ICONERROR);
        EndDialog(window, -1);
        return TRUE;
    }
}

int present(HWND owner, const Definition& d, bool editor) {
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog;
        WORD menu{}, class_id{}, title{};
    } frame{};
    frame.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | DS_MODALFRAME;
    frame.dialog.cx = 480;
    frame.dialog.cy = 300;
    try {
        Lab lab(d, editor);
        const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &frame.dialog, owner,
                                                    procedure, reinterpret_cast<LPARAM>(&lab));
        return result == -1 ? 1 : 0;
    } catch (const std::exception& problem) {
        MessageBoxW(owner, wide(problem.what()).c_str(), L"Strategy error", MB_OK | MB_ICONERROR);
        return 1;
    }
}
} // namespace

void show_strategy_lab(HWND owner) { present(owner, iron_basin(), true); }
int run_strategy_window(const Definition& d) { return present(nullptr, d, false); }

} // namespace sy::strategy
