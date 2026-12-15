#include "archipelago.h"

#include "game_code.h"
#include "json.h"
#include "log.h"
#include "memory.h"
#include "platform.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

bool sm3dl_ap_active = false;

namespace ap {
namespace {
namespace fs = std::filesystem;

constexpr const char *game_name = "Super Mario 3D Land";

// Ids, shared with worlds/sm3dl. A location is base + course index * 16 + kind.
constexpr int64_t base_id = 3'900'000;
constexpr int stride = 16;
enum Kind { Clear, GoldFlag, Medal, Checkpoint = 5, SecretExit = 6 }; // Medal + 0..2
constexpr int64_t item_world = base_id + 100;   // + n: World n; 9..16: Special World 1..8
constexpr int64_t item_power = base_id + 200;   // + Power
constexpr int64_t item_medal = base_id + 300;
constexpr int64_t item_filler = base_id + 400;  // + Filler
constexpr int64_t item_trap = base_id + 500;    // + Trap
enum Power { Mushroom, Fire, Leaf, Statue, Boomerang, Star, PowerCount };
enum Filler { OneUp, ThreeUp, MoreTime, StockMushroom, StockFire, StockLeaf, StockBoomerang };
enum Trap { TimerTrap, PowerDownTrap, ReverseTrap, NoDashTrap };
constexpr const char *power_names[] = {"Super Mushroom", "Fire Flower", "Super Leaf",
                                       "Statue Leaf",    "Boomerang Flower", "Super Star"};
constexpr int course_count = 136, bowser_course = 71, special_bowser_course = 135;
constexpr int frames_per_second_of_timer = 22;

enum class State { Off, Connecting, On };

struct Segment {
    std::string text;
    COLORREF colour;
};
struct Line {
    std::vector<Segment> segments;
    uint64_t at;
    uint64_t id;
};
constexpr COLORREF white = RGB(235, 235, 240), gold = RGB(250, 210, 80), magenta = RGB(238, 90, 238),
                   prog = RGB(185, 163, 245), useful = RGB(125, 155, 240), trap_red = RGB(250, 128, 114),
                   cyan = RGB(0, 225, 225), green = RGB(60, 240, 140), red = RGB(255, 100, 100),
                   grey = RGB(165, 165, 180), panel = RGB(16, 18, 28);

// ---- shared state: `mu` guards everything in this block ----
std::mutex mu;
std::deque<Line> lines;
uint64_t next_line = 1;
std::string server = "archipelago.gg:38281", slot_name, password;
std::string seed;
int my_slot = -1;
std::map<int, std::string> player_names, player_games;
std::map<std::string, std::map<int64_t, std::string>> item_names, location_names;
std::set<int64_t> slot_locations, server_checked;
// kept in the save folder, so a run works the same while the server is away:
std::vector<int64_t> items;   // in the server's order
size_t applied = 0;           // items whose one-time effect was queued
std::deque<int64_t> effects;  // one-time effects still to happen
std::set<int64_t> local_checks;
bool unsent_checks = false;
int goal = 0, medal_goal = 0;
bool death_link = false, special_worlds = false, have_slot = false, goal_done = false;
bool show_feed = true, show_tracker = false;

std::atomic<State> state{State::Off};
std::atomic<bool> stopping{false}, typing{false}, redraw{true}, death_pending{false};
std::atomic<uint64_t> link_kill_until{0}, reverse_until{0}, no_dash_until{0};
std::atomic<int> current_course{-1};
std::atomic<int> world_step{0}; // L or R was pressed on the map
fs::path run_dir;        // this run's save folder (active() only)
std::string run_key;     // which seed and slot it belongs to
SDL_Window *game_window = nullptr;
HWND game_hwnd = nullptr, dialog = nullptr;
std::thread worker;
std::mutex send_lock;
HINTERNET socket_handle = nullptr;
bool connect_at_start = false; // the launcher's Play button

std::wstring widen(const std::string &s) {
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
std::string narrow(const std::wstring &w) {
    std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}
std::string take_env(const wchar_t *name) {
    wchar_t buffer[512];
    const DWORD n = GetEnvironmentVariableW(name, buffer, DWORD(std::size(buffer)));
    if (!n || n >= std::size(buffer)) return {};
    SetEnvironmentVariableW(name, nullptr);
    return narrow(std::wstring(buffer, n));
}

void add_line(std::vector<Segment> segments) { // mu held
    lines.push_back({std::move(segments), SDL_GetTicks(), next_line++});
    while (lines.size() > 200) lines.pop_front();
    redraw = true;
}
void add_text(const std::string &text, COLORREF colour) { // mu held
    LOG("archipelago: %s", text.c_str());
    add_line({{text, colour}});
}
void notify(const std::string &text, COLORREF colour) {
    std::lock_guard lk(mu);
    add_text(text, colour);
}

fs::path ini_path() { return platform::data_dir() / "archipelago.ini"; }
void load_ini() { // the server and slot; the password is never written to disk
    std::ifstream f(ini_path());
    for (std::string l; std::getline(f, l);) {
        if (l.starts_with("server=")) server = l.substr(7);
        else if (l.starts_with("slot=")) slot_name = l.substr(5);
        else if (l.starts_with("feed=")) show_feed = l != "feed=0";
    }
}
void save_ini() { // mu held
    std::ofstream(ini_path(), std::ios::trunc)
        << "server=" << server << "\nslot=" << slot_name << "\nfeed=" << show_feed << "\n";
}

// mu held for both
void load_run() {
    std::ifstream f(run_dir / "run.txt");
    std::string key;
    int64_t n;
    while (f >> key >> n) {
        if (key == "goal") goal = int(n), have_slot = true;
        else if (key == "medal_goal") medal_goal = int(n);
        else if (key == "death_link") death_link = n != 0;
        else if (key == "special_worlds") special_worlds = n != 0;
        else if (key == "applied") applied = size_t(n);
        else if (key == "goal_done") goal_done = n != 0;
        else if (key == "item") items.push_back(n);
        else if (key == "effect") effects.push_back(n);
        else if (key == "check") local_checks.insert(n);
    }
}
void save_run() {
    if (run_dir.empty() || !have_slot) return;
    const auto pending = run_dir / "run.txt.new";
    std::ofstream f(pending, std::ios::trunc);
    f << "goal " << goal << "\nmedal_goal " << medal_goal << "\ndeath_link " << death_link << "\nspecial_worlds "
      << special_worlds << "\napplied " << applied << "\ngoal_done " << goal_done << "\n";
    for (int64_t id : items) f << "item " << id << "\n";
    for (int64_t id : effects) f << "effect " << id << "\n";
    for (int64_t id : local_checks) f << "check " << id << "\n";
    f.close();
    std::error_code ec;
    if (f) fs::rename(pending, run_dir / "run.txt", ec);
    if (!f || ec) LOG("archipelago: could not save %s", (run_dir / "run.txt").string().c_str());
}

bool have(int64_t id) { return std::find(items.begin(), items.end(), id) != items.end(); }
int count(int64_t id) { return int(std::count(items.begin(), items.end(), id)); }
// The game's world index: 0..7 are Worlds 1-8, 8 is World 8's second half, 9..16 are Special Worlds 1-8.
bool world_open(int world) {
    if (world <= 0) return true;
    if (world == 8) world = 7;
    return have(item_world + (world < 8 ? world + 1 : world));
}

// ---- server ----
void send(const std::string &json) {
    std::lock_guard lk(send_lock);
    if (socket_handle)
        WinHttpWebSocketSend(socket_handle, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                             const_cast<char *>(json.data()), DWORD(json.size()));
}

void send_checks() {
    std::string ids;
    bool won;
    {
        std::lock_guard lk(mu);
        for (int64_t id : local_checks)
            if (slot_locations.count(id) && !server_checked.count(id))
                ids += (ids.empty() ? "" : ",") + std::to_string(id);
        won = goal_done;
    }
    if (state != State::On) return;
    if (!ids.empty()) send("[{\"cmd\":\"LocationChecks\",\"locations\":[" + ids + "]}]");
    if (won) send("[{\"cmd\":\"StatusUpdate\",\"status\":30}]");
}

double unix_time() {
    using namespace std::chrono;
    return double(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count()) / 1000.0;
}

std::string lookup(std::map<std::string, std::map<int64_t, std::string>> &table, int player, int64_t id) {
    auto &names = table[player_games[player]];
    auto it = names.find(id);
    return it == names.end() ? "#" + std::to_string(id) : it->second;
}

void on_print(const Json &m) { // mu held
    std::vector<Segment> out;
    for (const Json &part : m["data"].a) {
        const std::string &type = part["type"].s, &text = part["text"].s;
        const int owner = int(part["player"].i());
        if (type == "player_id") {
            const int id = std::atoi(text.c_str());
            out.push_back({player_names.count(id) ? player_names[id] : "Player " + text, id == my_slot ? magenta : gold});
        } else if (type == "item_id") {
            const int flags = int(part["flags"].i());
            out.push_back({lookup(item_names, owner, std::atoll(text.c_str())),
                           flags & 1 ? prog : flags & 2 ? useful : flags & 4 ? trap_red : cyan});
        } else if (type == "location_id") {
            out.push_back({lookup(location_names, owner, std::atoll(text.c_str())), green});
        } else {
            out.push_back({text, white});
        }
    }
    if (!out.empty()) add_line(std::move(out));
}

std::string key_for(const std::string &seed_name, const std::string &slot) {
    // FNV-1a of the exact slot name: two names must not share a folder once unsafe characters are dropped
    uint32_t hash = 2166136261u;
    for (unsigned char c : slot) hash = (hash ^ c) * 16777619u;
    std::string key;
    for (char c : seed_name + "_" + slot)
        if (std::isalnum((unsigned char)c) || c == '_' || c == '-') key += c;
    char suffix[16];
    std::snprintf(suffix, sizeof suffix, "_%08x", hash);
    return key.substr(0, 64) + suffix;
}

// The game reads its save once at startup, so a run starts in a new process with its own save folder.
void relaunch(const std::string &key, const std::string &pass) {
    const auto folder = platform::data_dir() / "archipelago" / key;
    std::error_code ec;
    fs::create_directories(folder, ec);
    SetEnvironmentVariableW(L"SM3DL_SAVE_DIR", folder.c_str());
    SetEnvironmentVariableW(L"SM3DL_AP_RUN", widen(key).c_str());
    SetEnvironmentVariableW(L"SM3DL_AP_PASSWORD", pass.empty() ? nullptr : widen(pass).c_str());
    SetEnvironmentVariableW(L"SM3DL_AP_WAIT", std::to_wstring(GetCurrentProcessId()).c_str());
    wchar_t exe[32768];
    GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    std::wstring command = GetCommandLineW();
    STARTUPINFOW info{sizeof info};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &info, &process)) {
        notify("Could not restart the game for this run (error " + std::to_string(GetLastError()) + ").", red);
        return;
    }
    std::fflush(stderr);
    std::_Exit(0);
}

void handle(const Json &m) {
    const std::string &cmd = m["cmd"].s;
    if (cmd == "RoomInfo") {
        {
            std::lock_guard lk(mu);
            seed = m["seed_name"].s;
        }
        std::string games;
        for (const Json &g : m["games"].a) games += (games.empty() ? "" : ",") + quote(g.s);
        send("[{\"cmd\":\"GetDataPackage\",\"games\":[" + games + "]}]");
        return;
    }
    std::unique_lock lk(mu);
    if (cmd == "DataPackage") {
        for (const auto &[game, data] : m["data"]["games"].o) {
            for (const auto &[name, id] : data["item_name_to_id"].o) item_names[game][id.i()] = name;
            for (const auto &[name, id] : data["location_name_to_id"].o) location_names[game][id.i()] = name;
        }
        const std::string packet = "[{\"cmd\":\"Connect\",\"game\":" + quote(game_name) + ",\"name\":" + quote(slot_name) +
            ",\"password\":" + quote(password) + ",\"uuid\":\"sm3dl-recompiled\",\"version\":{\"major\":0,\"minor\":6,"
            "\"build\":0,\"class\":\"Version\"},\"items_handling\":7,\"tags\":[],\"slot_data\":true}]";
        lk.unlock();
        send(packet);
    } else if (cmd == "Connected") {
        const std::string key = key_for(seed, slot_name);
        if (!sm3dl_ap_active || key != run_key) {
            const std::string pass = password;
            lk.unlock();
            relaunch(key, pass);
            stopping = true;
            return;
        }
        my_slot = int(m["slot"].i());
        for (const Json &p : m["players"].a) player_names[int(p["slot"].i())] = p["alias"].s;
        for (const auto &[k, info] : m["slot_info"].o) player_games[std::atoi(k.c_str())] = info["game"].s;
        slot_locations.clear(), server_checked.clear();
        for (const Json &id : m["checked_locations"].a) slot_locations.insert(id.i()), server_checked.insert(id.i());
        for (const Json &id : m["missing_locations"].a) slot_locations.insert(id.i());
        const Json &options = m["slot_data"];
        goal = int(options["goal"].i()), medal_goal = int(options["medal_goal"].i());
        death_link = options["death_link"].i() != 0, special_worlds = options["special_worlds"].i() != 0;
        have_slot = true;
        save_run();
        state = State::On;
        add_text("Connected as " + slot_name + ". Press T to chat, F2 for the tracker.", green);
        if (death_link) add_text("DeathLink is on.", trap_red);
        const bool link = death_link;
        lk.unlock();
        if (link) send("[{\"cmd\":\"ConnectUpdate\",\"tags\":[\"DeathLink\"]}]");
        send_checks();
    } else if (cmd == "ConnectionRefused") {
        std::string why;
        for (const Json &e : m["errors"].a) why += (why.empty() ? "" : ", ") + e.s;
        add_text("Connection refused: " + why, red);
        stopping = true;
    } else if (cmd == "ReceivedItems") {
        size_t index = size_t(m["index"].i());
        if (index == 0) items.clear();
        if (index > items.size()) { // missed some: ask for the whole list
            lk.unlock();
            send("[{\"cmd\":\"Sync\"}]");
            return;
        }
        for (const Json &it : m["items"].a) {
            if (index++ < items.size()) continue;
            const int64_t id = it["item"].i();
            items.push_back(id);
            if (items.size() <= applied) continue; // its effect was queued in an earlier session
            applied = items.size();
            if (id >= item_filler) effects.push_back(id);
        }
        save_run();
    } else if (cmd == "RoomUpdate") {
        for (const Json &id : m["checked_locations"].a) server_checked.insert(id.i());
        for (const Json &p : m["players"].a) player_names[int(p["slot"].i())] = p["alias"].s;
        redraw = true;
    } else if (cmd == "PrintJSON") {
        on_print(m);
    } else if (cmd == "Bounced") {
        bool death = false;
        for (const Json &tag : m["tags"].a) death |= tag.s == "DeathLink";
        const Json &d = m["data"];
        if (!death || !death_link || d["source"].s == slot_name) return;
        death_pending = true;
        add_text("DeathLink: " + (d["cause"].s.empty() ? d["source"].s + " died." : d["cause"].s), trap_red);
    }
}

bool open_socket(const std::string &host, int port, bool tls, HINTERNET &session, HINTERNET &conn, HINTERNET &ws,
                 std::string &why) {
    session = WinHttpOpen(L"SM3DL-Archipelago/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
    if (session) WinHttpSetTimeouts(session, 5000, 5000, 5000, 0); // the server can be quiet for long
    conn = session ? WinHttpConnect(session, widen(host).c_str(), INTERNET_PORT(port), 0) : nullptr;
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", L"/", nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, tls ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    bool ok = req && WinHttpSetOption(req, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) &&
              WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
              WinHttpReceiveResponse(req, nullptr);
    if (ok) {
        DWORD code = 0, size = sizeof code;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &code, &size, WINHTTP_NO_HEADER_INDEX);
        ok = code == 101;
    }
    ws = ok ? WinHttpWebSocketCompleteUpgrade(req, 0) : nullptr;
    if (!ws) why = "error " + std::to_string(GetLastError());
    if (req) WinHttpCloseHandle(req);
    if (ws) return true;
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    conn = session = nullptr;
    return false;
}

void run_once(const std::string &host, int port, int scheme) {
    HINTERNET session = nullptr, conn = nullptr, ws = nullptr;
    std::string why;
    // no scheme given: wss first (archipelago.gg), then ws (a local server)
    if (!(scheme != 0 && open_socket(host, port, true, session, conn, ws, why)) &&
        !(scheme != 1 && !stopping && open_socket(host, port, false, session, conn, ws, why))) {
        notify("Could not reach " + host + ":" + std::to_string(port) + " (" + why + ").", red);
        return;
    }
    {
        std::lock_guard lk(send_lock);
        socket_handle = ws;
    }
    std::string message;
    std::vector<char> buffer(1 << 16);
    while (!stopping) {
        DWORD got = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
        if (WinHttpWebSocketReceive(ws, buffer.data(), DWORD(buffer.size()), &got, &type) != NO_ERROR ||
            type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) break;
        message.append(buffer.data(), got);
        if (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE) continue;
        Json packets;
        const char *p = message.c_str();
        if (parse(p, packets)) for (const Json &m : packets.a) handle(m);
        else LOG("archipelago: unreadable message (%zu bytes)", message.size());
        message.clear();
    }
    {
        std::lock_guard lk(send_lock);
        socket_handle = nullptr;
    }
    WinHttpWebSocketClose(ws, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
    WinHttpCloseHandle(ws);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
}

void work(std::string host, int port, int scheme) {
    for (int delay = 5; !stopping; delay = std::min(delay * 2, 60)) {
        state = State::Connecting;
        const uint64_t began = SDL_GetTicks();
        run_once(host, port, scheme);
        const bool was_on = state == State::On;
        state = State::Off;
        redraw = true;
        if (was_on || stopping) notify("Disconnected.", grey);
        if (!sm3dl_ap_active) break; // the first connection: the player is at the dialog and can try again
        if (SDL_GetTicks() - began > 60'000) delay = 5;
        if (!stopping) notify("Checks are kept. Trying again in " + std::to_string(delay) + " seconds.", grey);
        for (int i = 0; i < delay * 10 && !stopping; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void disconnect() {
    stopping = true;
    {
        std::lock_guard lk(send_lock); // wakes the receive
        if (socket_handle) WinHttpWebSocketShutdown(socket_handle, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
    }
    if (worker.joinable()) worker.join();
}

void connect() {
    disconnect();
    std::string host;
    {
        std::lock_guard lk(mu);
        host = server;
        save_ini();
        add_text("Connecting to " + server + "...", grey);
    }
    int scheme = -1;
    if (host.starts_with("wss://")) scheme = 1, host = host.substr(6);
    else if (host.starts_with("ws://")) scheme = 0, host = host.substr(5);
    int port = 38281;
    if (const size_t colon = host.rfind(':'); colon != std::string::npos)
        port = std::atoi(host.c_str() + colon + 1), host.resize(colon);
    stopping = false;
    state = State::Connecting;
    worker = std::thread(work, host, port, scheme);
}

// ---- the running game ----
// Addresses are for the European original revision, the only one this port builds.
uint32_t guest(uint32_t address) { return mem::is_committed(address) ? rd32(address) : 0; }

struct Game {
    uint32_t file = 0, session = 0;
    static Game find() {
        uint32_t p = guest(0x003e23c4); // Application -> root task -> game system -> game data
        for (uint32_t offset : {0x14u, 0x1cu, 0x90u, 0x1b0u})
            if (!p || !(p = guest(p + offset))) return {};
        const uint32_t holder = guest(p + 0x20), session = guest(p + 0x24);
        if (!holder || !session) return {};
        const uint32_t files = guest(holder + 4), index = guest(holder + 8);
        if (!files || index > 2) return {};
        const uint32_t file = files + index * 0x60;
        if (guest(file + 0x30) != uint32_t(course_count) || !guest(file + 0x34)) return {};
        return {file, session};
    }
    uint32_t course(int index) const { return rd32(file + 0x34) + uint32_t(index) * 0x20; }
    bool title() const { return rd32(session + 0x24) == 0; } // its demo and how-to-play scenes are course 0
    bool playing() const { return rd32(session + 0x20) != 0 && !title(); }
};

// The game's named flags: {bits, name pointers, count}.
uint32_t flag_mask(uint32_t flags, const char *ending, uint32_t address = 0) {
    const uint32_t names = guest(flags + 4), total = guest(flags + 8);
    for (uint32_t i = 0; names && i < std::min(total, 31u); ++i) {
        const uint32_t name = guest(names + i * 4);
        if (!name) continue;
        const char *text = reinterpret_cast<const char *>(recomp_mem + name);
        if (address ? std::strcmp(text, reinterpret_cast<const char *>(recomp_mem + address)) == 0
                    : std::string_view(text).ends_with(ending)) return 1u << i;
    }
    return 0;
}

void check(int course, int kind) { // mu held; saved and sent by the caller
    unsent_checks |= local_checks.insert(base_id + course * stride + kind).second;
}

void scan(const Game &g) { // mu held
    const bool was_done = goal_done;
    for (int i = 0; i < course_count; ++i) {
        const uint32_t c = g.course(i);
        const bool cleared = rd8(c + 4) == 2;
        if (cleared) check(i, Clear);
        if (rd8(c + 0x10) == 100) check(i, GoldFlag);
        if (const uint32_t flags = guest(c + 8); flags && guest(flags)) {
            static const char *const medals[] = {"[0]", "[1]", "[2]"};
            for (int n = 0; n < 3; ++n)
                if (guest(flags) & flag_mask(flags, medals[n])) check(i, Medal + n);
        }
        if (cleared && ((goal == 0 && i == bowser_course) || (goal == 1 && i == special_bowser_course))) goal_done = true;
    }
    if (const uint32_t flags = guest(g.file + 0x1c); goal == 0 && flags &&
        guest(flags) & flag_mask(flags, nullptr, 0x003a21a4)) goal_done = true; // the normal ending was seen
    if (goal == 2 && count(item_medal) >= medal_goal) goal_done = true;
    const int course = int(rd32(g.session + 0x24));
    const bool playing = g.playing() && course >= 0 && course < course_count;
    current_course = playing ? course : -1;
    if (playing) {
        for (int n = 0; n < 3; ++n)
            if (rd8(g.session + 0xc + n)) check(course, Medal + n);
        if (rd32(g.session + 0x14) == 1) check(course, Checkpoint);
    }
    if (!unsent_checks && goal_done == was_done) return;
    unsent_checks = false;
    if (goal_done && !was_done) add_text("Goal complete!", gold);
    save_run();
    std::thread(send_checks).detach(); // the socket may block; the game must not
}

uint8_t stock_code(int filler) { // the reserve slot's item numbers
    switch (filler) {
    case StockMushroom: return 1;
    case StockFire: return 2;
    case StockLeaf: return 3;
    default: return 5;
    }
}

void apply_effects(const Game &g) { // mu held
    if (effects.empty() || g.title()) return;
    const int64_t id = effects.front();
    const bool playing = g.playing();
    const uint32_t time = g.session + 0x18;
    if (id >= item_trap) {
        if (!playing) return; // traps wait for a course
        switch (int(id - item_trap)) {
        case TimerTrap: // half the clock, never below 50
            wr32(time, std::max<uint32_t>(std::min<uint32_t>(rd32(time), 50 * frames_per_second_of_timer), rd32(time) / 2));
            break;
        case PowerDownTrap: return; // applied in the player's own update
        case ReverseTrap: reverse_until = SDL_GetTicks() + 15'000; break;
        case NoDashTrap: no_dash_until = SDL_GetTicks() + 20'000; break;
        }
    } else {
        const int filler = int(id - item_filler);
        if (filler == OneUp || filler == ThreeUp) {
            wr16(g.file + 0x3e, uint32_t(std::min(999, int(rd16(g.file + 0x3e)) + (filler == OneUp ? 1 : 3))));
        } else if (filler == MoreTime) {
            if (!playing) return;
            wr32(time, std::min<uint32_t>(999 * frames_per_second_of_timer, rd32(time) + 100 * frames_per_second_of_timer));
        } else {
            // The reserve icon is made when a course starts, so fill the slot on the map.
            if (playing || rd8(g.file + 8)) {
                if (effects.size() > 1) effects.push_back(id), effects.pop_front();
                return;
            }
            wr8(g.file + 8, stock_code(filler));
        }
    }
    effects.pop_front();
    save_run();
}

void tick() { // on the game's thread, at most once per frame
    static uint64_t last = 0, last_scan = 0;
    const uint64_t now = SDL_GetTicks();
    if (now - last < 16) return;
    last = now;
    const Game g = Game::find();
    if (!g.file) return;
    std::lock_guard lk(mu);
    if (!have_slot) return;
    wr16(g.file + 0x40, uint32_t(std::min(999, count(item_medal)))); // medal gates count received medals
    if (g.playing() && death_pending.exchange(false)) {
        link_kill_until = now + 15'000;
        wr32(g.session + 0x18, 1); // time up
    }
    apply_effects(g);
    if (now - last_scan < 200) return;
    last_scan = now;
    scan(g);
}

void call_guest(Ctx *ctx, uint32_t address) {
    const RecompEntry *first = game_code::functions(), *end = first + game_code::function_count();
    const auto it = std::lower_bound(first, end, address, [](const RecompEntry &e, uint32_t a) { return e.addr < a; });
    if (it == end || it->addr != address || !it->fn) fatal("Archipelago: game function %08x is missing", address);
    it->fn(ctx);
}

// Player figures: 0 Super, 1 Small, 2 Fire, 3 Tanooki, 4 Boomerang, 5 Statue, 6 invincible (assist; never locked).
int allowed_figure(int now, int wanted, int *blocked) { // mu held
    const int needs[] = {Mushroom, -1, Fire, Leaf, Boomerang, Statue, -1};
    if (wanted < 0 || wanted > 6 || wanted == now) return wanted;
    const int power = wanted == 0 && now != 1 ? -1 : needs[wanted]; // losing a power-up is always allowed
    if (power < 0 || have(item_power + power)) return wanted;
    *blocked = power;
    if (wanted == 5 && have(item_power + Leaf)) return 3;
    if (now == 1 && wanted != 0 && have(item_power + Mushroom)) return 0;
    return now;
}

void change_figure(Ctx *ctx) { // replaces the request at 0x225e1c, which stores the next figure at +4
    const uint32_t figure = ctx->r[0];
    const int now = int(rd32(figure));
    call_guest(ctx, 0x00225e1c);
    std::lock_guard lk(mu);
    if (!have_slot) return;
    int blocked = -1;
    const int wanted = int(rd32(figure + 4)), result = allowed_figure(now, wanted, &blocked);
    if (result != wanted) wr32(figure + 4, uint32_t(result));
    static uint64_t told = 0;
    if (blocked >= 0 && SDL_GetTicks() - told > 2000) {
        told = SDL_GetTicks();
        add_text(std::string(power_names[blocked]) + " is still locked.", red);
    }
}

void player_update(Ctx *ctx) { // the star/blink controller, once per player update
    bool power_down = false;
    {
        std::lock_guard lk(mu);
        if (!have_slot) return;
        const uint32_t control = ctx->r[0];
        if (!have(item_power + Star) && rd8(control + 0x19) && rd32(control + 0x1c) > 1 && rd32(rd32(control + 0x14)) != 6) {
            wr32(control + 0x1c, 1); // ends on this update
            add_text("Super Star is still locked.", red);
        }
        if (!effects.empty() && effects.front() == item_trap + PowerDownTrap) {
            power_down = true;
            effects.pop_front();
            save_run();
        }
    }
    if (!power_down) return;
    uint32_t p = guest(0x003e23c4); // Application -> player -> ... -> figure
    for (uint32_t offset : {0x5cu, 0x74u, 0x40u})
        if (!p || !(p = guest(p + offset))) return;
    const Ctx saved = *ctx;
    ctx->r[13] -= 16;
    wr32(ctx->r[13], 1);
    ctx->r[0] = p, ctx->r[1] = ctx->r[13];
    call_guest(ctx, 0x00225e1c);
    *ctx = saved;
}

void player_died() {
    static uint64_t last = 0;
    const uint64_t now = SDL_GetTicks(), gap = now - last;
    last = now; // called on every frame of the death scene
    if (gap < 1000) return;
    if (now < link_kill_until.exchange(0)) return; // not passed on again
    std::string packet;
    {
        std::lock_guard lk(mu);
        if (!death_link || state != State::On) return;
        add_text("DeathLink: you died.", trap_red);
        packet = "[{\"cmd\":\"Bounce\",\"tags\":[\"DeathLink\"],\"data\":{\"time\":" + std::to_string(unix_time()) +
                 ",\"source\":" + quote(slot_name) + ",\"cause\":" + quote(slot_name + " lost a life in 3D Land.") + "}}]";
    }
    std::thread([packet] { send(packet); }).detach();
}

// ---- chat, feed and tracker ----
std::string chat;               // main thread only
std::vector<std::string> chat_history;
size_t chat_at = 0;
bool opening_key = false;       // the T that opened the box also arrives as text, until the next key

void open_chat() {
    typing = true;
    chat.clear(), chat_at = chat_history.size();
    SDL_StartTextInput(game_window);
    redraw = true;
}
void close_chat() {
    typing = false;
    SDL_StopTextInput(game_window);
    redraw = true;
}

struct Picture { // a panel of wrapped text
    SDL_Texture *texture = nullptr;
    int w = 0, h = 0, scale = 0, width = 0;
    bool used = false;
};
std::map<std::string, Picture> pictures;

const Picture &picture(SDL_Renderer *renderer, const std::string &key, const std::vector<std::vector<Segment>> &rows,
                       int width, int font_px) {
    Picture &pic = pictures[key];
    pic.used = true;
    if (pic.texture && pic.scale == font_px && pic.width == width) return pic;
    if (pic.texture) SDL_DestroyTexture(pic.texture);
    pic = {nullptr, 0, 0, font_px, width, true};
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT font = CreateFontW(-font_px, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    SelectObject(dc, font);
    TEXTMETRICW metrics;
    GetTextMetricsW(dc, &metrics);
    struct Word { std::wstring text; COLORREF colour; int x, y; };
    std::vector<Word> words;
    const int pad = font_px / 2, inner = width - pad * 2;
    int x = 0, y = 0, widest = 0;
    for (const auto &row : rows) {
        x = 0;
        for (const Segment &segment : row) {
            const std::wstring text = widen(segment.text);
            for (size_t at = 0; at < text.size();) {
                size_t end = at;
                while (end < text.size() && text[end] != L' ' && end - at < 60) ++end;
                while (end < text.size() && text[end] == L' ') ++end;
                const std::wstring word = text.substr(at, end - at);
                SIZE size;
                GetTextExtentPoint32W(dc, word.c_str(), int(word.size()), &size);
                if (x && x + size.cx > inner) x = 0, y += metrics.tmHeight;
                words.push_back({word, segment.colour, x, y});
                x += size.cx, widest = std::max(widest, x);
                at = end;
            }
        }
        y += metrics.tmHeight;
    }
    pic.w = std::min(widest, inner) + pad * 2, pic.h = y + pad;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof info.bmiHeader, pic.w, -pic.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *bits = nullptr;
    if (HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0)) {
        const HGDIOBJ previous = SelectObject(dc, bitmap);
        const RECT all{0, 0, pic.w, pic.h};
        const HBRUSH brush = CreateSolidBrush(panel);
        FillRect(dc, &all, brush);
        DeleteObject(brush);
        SetBkMode(dc, TRANSPARENT);
        for (const Word &word : words) {
            SetTextColor(dc, word.colour);
            TextOutW(dc, pad + word.x, pad / 2 + word.y, word.text.c_str(), int(word.text.size()));
        }
        GdiFlush();
        if (SDL_Surface *surface = SDL_CreateSurfaceFrom(pic.w, pic.h, SDL_PIXELFORMAT_XRGB8888, bits, pic.w * 4)) {
            pic.texture = SDL_CreateTextureFromSurface(renderer, surface);
            SDL_DestroySurface(surface);
        }
        SelectObject(dc, previous);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
    DeleteObject(font);
    if (pic.texture) SDL_SetTextureBlendMode(pic.texture, SDL_BLENDMODE_BLEND);
    return pic;
}

std::string place_name(int world) { return world < 9 ? std::to_string(std::min(world, 7) + 1) : "S" + std::to_string(world - 8); }

std::vector<std::vector<Segment>> tracker_rows() { // mu held
    std::vector<std::vector<Segment>> rows;
    const size_t total = slot_locations.size();
    rows.push_back({{"Archipelago  ", gold}, {std::to_string(server_checked.size()) + "/" + std::to_string(total) + " checks   ", white},
                    {"Star Medals " + std::to_string(count(item_medal)) + (goal == 2 ? "/" + std::to_string(medal_goal) : ""), gold}});
    std::vector<Segment> worlds{{"Worlds  ", grey}};
    for (int w = 0; w < (special_worlds ? 17 : 8); ++w)
        if (w != 8) worlds.push_back({place_name(w) + " ", world_open(w) ? green : RGB(95, 95, 110)});
    rows.push_back(std::move(worlds));
    std::vector<Segment> powers{{"Power-ups  ", grey}};
    for (int p = 0; p < PowerCount; ++p)
        powers.push_back({std::string(power_names[p]) + (p + 1 < PowerCount ? ", " : ""),
                          have(item_power + p) ? green : RGB(95, 95, 110)});
    rows.push_back(std::move(powers));
    const int course = current_course;
    if (course >= 0) {
        rows.push_back({{"This course", gold}});
        for (int kind = 0; kind < stride; ++kind) {
            const int64_t id = base_id + course * stride + kind;
            if (!slot_locations.count(id)) continue;
            const bool done = server_checked.count(id) || local_checks.count(id);
            rows.push_back({{(done ? "✓ " : "• ") + location_names[game_name][id], done ? green : white}});
        }
    } else {
        rows.push_back({{"Checks left", gold}});
        for (int w = 0; w < 17; ++w) {
            if (w == 8 || !world_open(w)) continue;
            int left = 0;
            for (int64_t id : slot_locations) {
                int world = int((id - base_id) / stride / 8);
                if (world == 8) world = 7;
                left += world == w && !server_checked.count(id);
            }
            if (left) rows.push_back({{"World " + place_name(w) + ": ", white}, {std::to_string(left), cyan}});
        }
    }
    return rows;
}

// ---- the connect window ----
enum { IdServer = 101, IdSlot, IdPassword };

std::string field(int id) {
    wchar_t text[256]{};
    GetDlgItemTextW(dialog, id, text, int(std::size(text)));
    std::string s = narrow(text);
    if (id != IdPassword) {
        while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
        while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
    }
    return s;
}

LRESULT CALLBACK dialog_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_COMMAND && LOWORD(wparam) == IDOK) {
        const std::string new_server = field(IdServer), new_slot = field(IdSlot), new_password = field(IdPassword);
        if (new_server.empty() || new_slot.empty()) {
            MessageBoxW(hwnd, L"Enter the server address and your slot name.", L"Archipelago", MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        DestroyWindow(hwnd);
        disconnect();
        {
            std::lock_guard lk(mu);
            server = new_server, slot_name = new_slot, password = new_password;
        }
        connect();
        return 0;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wparam) == IDCANCEL)) return DestroyWindow(hwnd), 0;
    if (message == WM_DESTROY) {
        dialog = nullptr;
        SetForegroundWindow(game_hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void open_dialog() {
    if (dialog) {
        SetForegroundWindow(dialog);
        return;
    }
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW window_class{};
    window_class.lpfnWndProc = dialog_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    window_class.lpszClassName = L"SM3DLArchipelago";
    RegisterClassW(&window_class);
    const UINT dpi = GetDpiForWindow(game_hwnd);
    const auto px = [dpi](int n) { return MulDiv(n, int(dpi), 96); };
    RECT size{0, 0, px(400), px(236)}, parent{};
    AdjustWindowRectExForDpi(&size, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, 0, dpi);
    GetWindowRect(game_hwnd, &parent);
    const int w = size.right - size.left, h = size.bottom - size.top;
    dialog = CreateWindowExW(WS_EX_CONTROLPARENT, L"SM3DLArchipelago", L"Connect to Archipelago", WS_POPUP | WS_CAPTION | WS_SYSMENU,
                             (parent.left + parent.right - w) / 2, (parent.top + parent.bottom - h) / 2, w, h,
                             game_hwnd, nullptr, instance, nullptr);
    if (!dialog) return;
    static HFONT font = nullptr;
    if (font) DeleteObject(font);
    font = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    const auto control = [&](const wchar_t *type, const std::wstring &text, DWORD style, int x, int y, int cw, int ch, int id) {
        HWND child = CreateWindowExW(std::wstring_view(type) == L"EDIT" ? WS_EX_CLIENTEDGE : 0, type, text.c_str(),
                                     WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(cw), px(ch), dialog,
                                     reinterpret_cast<HMENU>(INT_PTR(id)), instance, nullptr);
        SendMessageW(child, WM_SETFONT, WPARAM(font), TRUE);
        return child;
    };
    std::string s, n;
    {
        std::lock_guard lk(mu);
        s = server, n = slot_name;
    }
    control(L"STATIC", L"Server", 0, 16, 23, 80, 22, 0);
    control(L"EDIT", widen(s), WS_TABSTOP | ES_AUTOHSCROLL, 104, 18, 280, 28, IdServer);
    control(L"STATIC", L"Slot name", 0, 16, 61, 80, 22, 0);
    HWND slot = control(L"EDIT", widen(n), WS_TABSTOP | ES_AUTOHSCROLL, 104, 56, 280, 28, IdSlot);
    control(L"STATIC", L"Password", 0, 16, 99, 80, 22, 0);
    control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 104, 94, 280, 28, IdPassword);
    control(L"STATIC", L"Each run has its own save. The game restarts when you join a new one; your normal save is not touched.",
            0, 16, 136, 368, 42, 0);
    control(L"BUTTON", L"Connect", WS_TABSTOP | BS_DEFPUSHBUTTON, 176, 192, 100, 30, IDOK);
    control(L"BUTTON", L"Cancel", WS_TABSTOP, 284, 192, 100, 30, IDCANCEL);
    ShowWindow(dialog, SW_SHOW);
    SetFocus(slot);
}

bool SDLCALL dialog_keys(void *, MSG *message) { // Tab, Enter and Esc in the connect window
    return !(dialog && IsDialogMessageW(dialog, message));
}
} // namespace

void startup() {
    run_key = take_env(L"SM3DL_AP_RUN");
    password = take_env(L"SM3DL_AP_PASSWORD");
    connect_at_start = !take_env(L"SM3DL_AP_CONNECT").empty();
    if (const std::string pid = take_env(L"SM3DL_AP_WAIT"); !pid.empty()) // the process this one replaces
        if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, DWORD(std::strtoul(pid.c_str(), nullptr, 10)))) {
            WaitForSingleObject(process, 10'000);
            CloseHandle(process);
        }
    load_ini();
    if (run_key.empty()) return;
    run_dir = platform::state_dir();
    load_run();
    sm3dl_ap_active = true;
    LOG("archipelago: run %s", run_key.c_str());
}

bool active() { return sm3dl_ap_active; }

void attach(SDL_Window *window) {
    game_window = window;
    game_hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                         SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    SDL_SetWindowsMessageHook(dialog_keys, nullptr);
    if (sm3dl_ap_active || connect_at_start) connect();
}

const wchar_t *menu_label(int item) {
    switch (item) {
    case MenuConnect: return state == State::Off ? (sm3dl_ap_active ? L"Reconnect..." : L"Connect...") : L"Disconnect";
    case MenuChat: return L"Chat (T)";
    case MenuFeed: return L"Show messages";
    case MenuTracker: return L"Tracker (F2)";
    default: return L"&Archipelago";
    }
}

bool menu_checked(int item) {
    std::lock_guard lk(mu);
    return (item == MenuFeed && show_feed) || (item == MenuTracker && show_tracker);
}

void menu_command(int item) {
    if (item == MenuConnect) {
        if (state == State::Off) open_dialog();
        else disconnect();
    } else if (item == MenuChat) {
        open_chat();
    } else {
        std::lock_guard lk(mu);
        if (item == MenuFeed) show_feed = !show_feed, save_ini();
        if (item == MenuTracker) show_tracker = !show_tracker;
    }
    redraw = true;
}

bool event(const SDL_Event &e) {
    if (!typing) {
        if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) return false;
        if (e.key.scancode == SDL_SCANCODE_T && (sm3dl_ap_active || state != State::Off)) return open_chat(), opening_key = true;
        if (e.key.scancode == SDL_SCANCODE_F2 && sm3dl_ap_active) return menu_command(MenuTracker), true;
        return false;
    }
    if (e.type == SDL_EVENT_TEXT_INPUT) {
        if (!opening_key && chat.size() < 400)
            chat += e.text.text;
        redraw = true;
        return true;
    }
    if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) return close_chat(), false;
    if (e.type != SDL_EVENT_KEY_DOWN) return false;
    if (!e.key.repeat) opening_key = false;
    switch (e.key.scancode) {
    case SDL_SCANCODE_BACKSPACE:
        while (!chat.empty() && (chat.back() & 0xC0) == 0x80) chat.pop_back();
        if (!chat.empty()) chat.pop_back();
        break;
    case SDL_SCANCODE_UP:
        if (chat_at > 0) chat = chat_history[--chat_at];
        break;
    case SDL_SCANCODE_DOWN:
        if (chat_at < chat_history.size()) chat = ++chat_at < chat_history.size() ? chat_history[chat_at] : "";
        break;
    case SDL_SCANCODE_V:
        if (e.key.mod & SDL_KMOD_CTRL)
            if (char *text = SDL_GetClipboardText()) {
                for (const char *p = text; *p && chat.size() < 400; ++p)
                    if ((unsigned char)*p >= 0x20) chat += *p;
                SDL_free(text);
            }
        break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
        if (!chat.empty()) {
            chat_history.push_back(chat);
            if (state == State::On) std::thread([text = chat] { send("[{\"cmd\":\"Say\",\"text\":" + quote(text) + "}]"); }).detach();
            else notify("Not connected.", red);
        }
        close_chat();
        break;
    case SDL_SCANCODE_ESCAPE: close_chat(); break;
    default: break;
    }
    redraw = true;
    return true;
}

void filter_input(frontend::Input &input) {
    static bool release = false; // after typing, wait until Enter (Start) is let go
    if (typing || dialog) {
        input = {}, release = true;
        return;
    }
    if (release) {
        if (input.buttons) {
            input = {};
            return;
        }
        release = false;
    }
    if (!sm3dl_ap_active) return;
    static uint32_t held = 0;
    const uint32_t pressed = input.buttons & ~held;
    held = input.buttons;
    if (current_course < 0) {
        if (pressed & (frontend::BTN_L | frontend::BTN_R)) world_step = pressed & frontend::BTN_L ? -1 : 1;
        return;
    }
    const uint64_t now = SDL_GetTicks();
    if (now < reverse_until) input.circle_x = int16_t(-input.circle_x), input.circle_y = int16_t(-input.circle_y);
    if (now < no_dash_until) input.buttons &= ~uint32_t(frontend::BTN_X | frontend::BTN_Y);
}

bool needs_redraw() {
    static uint64_t last = 0; // fades and the caret
    if (redraw.exchange(false)) return true;
    const uint64_t now = SDL_GetTicks();
    if (now - last < 100) return false;
    last = now;
    if (typing) return true;
    std::lock_guard lk(mu);
    return !lines.empty() && now - lines.back().at < 10'500;
}

void paint(uint64_t hash, uint32_t width, uint32_t height, std::vector<uint8_t> &rgba) {
    const bool medal = hash == 0xb48a276bbe9074b6ull, title = hash == 0x36034be5bfdfa094ull;
    if (!medal && !title) return;
    // Archipelago's logo in its 512x512 picture; over: which discs take a bite out of this one (patch/medal.py has the same)
    struct Disc { float x, y, r, g, b; int over[2]; };
    static constexpr Disc discs[] = {{256, 101, 250, 28, 14, {1, 2}}, {111, 183, 255, 206, 10, {3, -1}},
                                     {401, 183, 62, 207, 12, {4, -1}}, {111, 325, 86, 162, 246, {5, -1}},
                                     {401, 325, 176, 92, 226, {5, -1}}, {256, 411, 255, 132, 22, {-1, -1}}};
    constexpr float radius = 100, gap = 22;
    // the O of MARIO, whose place the logo takes: its corners in the texture's native pixels, clockwise
    static constexpr float corners[][2] = {{199.3f, 8.9f}, {220.7f, 8.1f}, {234, 22.1f}, {231.4f, 47.1f},
                                           {212.9f, 61.7f}, {193.6f, 58.9f}, {187.4f, 42.9f}, {189.3f, 25.7f}};
    const float scale = float(width) / (medal ? 32.0f : 256.0f); // texture pixels per native pixel
    const float down = title && scale > 1 ? 2.8f : 0.0f;         // the HD pack's O is a little lower
    const float cx = medal ? 15.9f : 210.5f, cy = medal ? 240.4f : 35.0f + down;
    const float logo_w = medal ? 17.0f : 46.0f, logo_h = medal ? 17.0f : 52.0f;
    const float cosine = medal ? 1.0f : 0.9925f, sine = medal ? 0.0f : 0.1219f; // 7 degrees, as the letters lean
    const float per_pixel = 512.0f / ((logo_w + logo_h) / 2 * scale);           // logo units per texture pixel
    const auto depth = [&](const Disc &disc, float x, float y) { // from the edge, in logo units
        float d = radius - std::hypot(x - disc.x, y - disc.y);
        for (int over : disc.over)
            if (over >= 0) d = std::min(d, std::hypot(x - discs[over].x, y - discs[over].y) - radius - gap);
        return d;
    };
    for (uint32_t row = 0; row < height; ++row)
        for (uint32_t col = 0; col < width; ++col) {
            const float px = (float(col) + 0.5f) / scale, py = (float(row) + 0.5f) / scale, dx = px - cx, dy = py - cy;
            if (std::abs(dx) > logo_w * 0.7f || std::abs(dy) > logo_h * 0.7f) continue;
            uint8_t *pixel = &rgba[(size_t(row) * width + col) * 4];
            const auto blend = [&](const float (&colour)[3], float a) {
                if ((a = std::clamp(a, 0.0f, 1.0f)) <= 0) return;
                const float under = float(pixel[3]) / 255.0f * (1 - a), total = a + under;
                for (int i = 0; i < 3; ++i)
                    pixel[i] = uint8_t(std::lround((std::clamp(colour[i], 0.0f, 255.0f) * a + float(pixel[i]) * under) / total));
                pixel[3] = uint8_t(std::lround(total * 255));
            };
            if (medal) {
                blend({255, 250, 225}, (8.8f - std::hypot(dx, dy)) * scale + 0.5f); // over the star
            } else {
                float edge = 99; // the O's place, in the letters' own black
                for (size_t i = 0; i < std::size(corners); ++i) {
                    const auto &a = corners[i], &b = corners[(i + 1) % std::size(corners)];
                    const float ex = b[0] - a[0], ey = b[1] - a[1];
                    edge = std::min(edge, (ex * (py - down - a[1]) - ey * (px - a[0])) / std::hypot(ex, ey));
                }
                blend({20, 19, 22}, (edge + 1.1f) * scale + 0.5f);
            }
            const float x = (dx * cosine + dy * sine) * 512 / logo_w + 256, y = (dy * cosine - dx * sine) * 512 / logo_h + 256;
            for (const Disc &disc : discs) {
                const float d = depth(disc, x, y);
                if (d < -per_pixel) continue;
                // a bevel like the letters': edges facing up and left are light, the others dark
                const float gx = depth(disc, x + 2, y) - d, gy = depth(disc, x, y + 2) - d, length = std::max(std::hypot(gx, gy), 0.001f);
                const float light = (gx * 0.45f + gy * 0.9f) / length * std::clamp((15 - d) / 5, 0.0f, 1.0f);
                const float face = 1.04f - (y - disc.y) / radius * 0.07f;
                float colour[] = {disc.r * face, disc.g * face, disc.b * face};
                for (float &c : colour) c = light > 0 ? c + (255 - c) * 0.55f * light : c * (1 + 0.5f * light);
                blend(colour, d / per_pixel + 0.5f);
            }
        }
}

void draw(SDL_Renderer *renderer, float width, float height) {
    int output_w = 0, output_h = 0;
    SDL_GetRenderOutputSize(renderer, &output_w, &output_h);
    const float unit = std::max(1.0f, std::min(float(output_w) / width, float(output_h) / height)); // pixels per native pixel
    const int font = std::max(11, int(std::lround(8.0f * unit)));
    for (auto &[key, pic] : pictures) pic.used = false;
    const auto show = [&](const Picture &pic, float x, float y, float alpha) {
        if (!pic.texture) return;
        SDL_SetTextureAlphaModFloat(pic.texture, alpha);
        const SDL_FRect dest{x, y, float(pic.w) / unit, float(pic.h) / unit};
        SDL_RenderTexture(renderer, pic.texture, nullptr, &dest);
    };
    const bool chatting = typing;
    std::lock_guard lk(mu);
    float y = height - 34;
    const int text_width = int(std::min(width * 0.6f, 290.0f) * unit);
    if (chatting) {
        const bool caret = SDL_GetTicks() / 500 % 2;
        const std::string text = "> " + chat + (caret ? "_" : " ");
        const Picture &pic = picture(renderer, "chat " + text, {{{text, white}}}, text_width, font);
        y -= float(pic.h) / unit;
        show(pic, 6, y, 0.95f);
        y -= 2;
    }
    if (show_feed || chatting) {
        const uint64_t now = SDL_GetTicks();
        int shown = 0;
        for (auto it = lines.rbegin(); it != lines.rend() && shown < (chatting ? 14 : 6) && y > 45; ++it, ++shown) {
            const uint64_t age = now - it->at;
            if (!chatting && age > 10'000) break;
            const Picture &pic = picture(renderer, "line " + std::to_string(it->id), {it->segments}, text_width, font);
            y -= float(pic.h) / unit + 1;
            show(pic, 6, y, 0.85f * (chatting || age < 9000 ? 1.0f : float(10'000 - age) / 1000.0f));
        }
    }
    if (show_tracker && sm3dl_ap_active) {
        const auto rows = tracker_rows();
        std::string key = "tracker";
        for (const auto &row : rows)
            for (const Segment &s : row) key += s.text + std::to_string(s.colour);
        const Picture &pic = picture(renderer, key, rows, int(190 * unit), std::max(11, int(std::lround(7.0f * unit))));
        show(pic, width - float(pic.w) / unit - 6, 44, 0.9f);
    }
    std::erase_if(pictures, [](auto &entry) {
        if (entry.second.used) return false;
        if (entry.second.texture) SDL_DestroyTexture(entry.second.texture);
        return true;
    });
}

} // namespace ap

int sm3dl_ap_enter(Ctx *ctx, uint32_t addr) {
    using namespace ap;
    static thread_local bool changing = false;
    switch (addr) {
    case 0x0028e688: // al::getApplication, called throughout every frame
        tick();
        return 0;
    case 0x00225e1c:
        if (changing) return 0;
        changing = true;
        change_figure(ctx);
        changing = false;
        return 1;
    case 0x0019f67c:
        player_update(ctx);
        return 0;
    case 0x0012266c: // the stage scene's death state
        player_died();
        return 0;
    case 0x0014aa38: { // Mario is in the world-warp pipe
        std::lock_guard lk(mu);
        if (const int course = current_course; course >= 0) check(course, SecretExit);
        return 0;
    }
    case 0x00258290: { // is this world open?
        std::lock_guard lk(mu);
        ctx->r[0] = world_open(int(ctx->r[0]));
        return 1;
    }
    case 0x00260780: { // is the path past this course open? A world's last course leads to the next world.
        const int course = int(ctx->r[0]), next = course / 8 + 1;
        if (course % 8 != 7 || next == 8 || next > 16) return 0;
        std::lock_guard lk(mu);
        ctx->r[0] = world_open(next);
        return 1;
    }
    case 0x0032bbc8: { // which world tab was touched on the map? L and R go to the next open world.
        const int step = world_step.exchange(0);
        if (!step) return 0;
        std::lock_guard lk(mu);
        // This also reaches a Special World whose warp pipe is in a world that is still locked.
        const int from = int(rd32(ctx->r[4] + 4));
        for (int world = (from == 8 && step < 0 ? 7 : from) + step; world >= 0 && world <= 16; world += step)
            if (world != 8 && world_open(world)) {
                ctx->r[0] = uint32_t(world);
                return 1;
            }
        return 0;
    }
    case 0x00326660: // did the course end through a world-warp pipe? Into a locked world it is a plain exit,
        // because the map would play the arrival at a pipe that only the next world has.
        if (const int course = current_course; course >= 0) {
            std::lock_guard lk(mu);
            if (!world_open(course / 8 + 1)) return ctx->r[0] = 0, 1;
        }
        return 0;
    case 0x0025730c: { // set the map position (world, course): stay out of worlds that are not open
        std::lock_guard lk(mu);
        int world = int(ctx->r[1]);
        if (world < 0 || world > 16 || world_open(world)) return 0;
        while (!world_open(world)) --world;
        ctx->r[1] = uint32_t(world), ctx->r[2] = 0;
        return 0;
    }
    }
    return 0;
}
