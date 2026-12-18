#include "imx_device.h"
#include "imx_api.h"
#include "request_retry.h"

#include <ctime>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace imx {

std::string json_escape(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
        else if (c == '\n') o += "\\n";
        else if (c < 0x20) o += ' ';
        else o += static_cast<char>(c);
    }
    return o;
}

namespace {

std::string home() {
    const char* h = std::getenv("HOME");
    return h && *h ? h : "/tmp";
}

std::string read_file(const std::string& p) {
    std::string s;
    if (FILE* f = std::fopen(p.c_str(), "r")) {
        char b[512];
        size_t n;
        while ((n = std::fread(b, 1, sizeof b, f)) > 0) s.append(b, n);
        std::fclose(f);
    }
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

bool write_private(const std::string& p, const std::string& text) {
    const int fd = ::open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    const bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    ::close(fd);
    return ok;
}

// Runs a program (no shell) and returns what it printed.
std::string capture(const std::vector<std::string>& argv) {
    int fd[2];
    if (pipe(fd)) return {};
    std::vector<char*> a;
    for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
    a.push_back(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(fd[1], 1);
        const int nul = ::open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 2); }
        close(fd[0]);
        close(fd[1]);
        execvp(a[0], a.data());
        _exit(127);
    }
    close(fd[1]);
    std::string out;
    char buf[4096];
    ssize_t n;
    while ((n = read(fd[0], buf, sizeof buf)) > 0) out.append(buf, static_cast<size_t>(n));
    close(fd[0]);
    int st = 0;
    if (pid > 0) waitpid(pid, &st, 0);
    return out;
}

std::string pct(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.') o += static_cast<char>(c);
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

struct Job {
    Req kind;
    int id{0};
    std::string method, path, json, file, tag;
    std::vector<std::string> headers;
    std::string save_to;   // Image: the cache file
};

class CurlApi final : public Api {
public:
    CurlApi() {
        dir_ = home() + "/.config/zero-imx";
        device_id_ = dev::device_id();          // sent with every request: account recovery (v1.9)
        cache_ = home() + "/.cache/zero-imx";
        mkdir((home() + "/.config").c_str(), 0755);
        mkdir(dir_.c_str(), 0700);
        mkdir((home() + "/.cache").c_str(), 0755);
        mkdir(cache_.c_str(), 0755);
        server_ = read_file(dir_ + "/server");
        if (const char* e = std::getenv("ZERO_IMX_SERVER"); e && *e) { server_ = e; server_from_env_ = true; }
        if (server_.empty()) server_ = read_file("/etc/zero-imx-server.conf");
        if (server_.empty()) server_ = "http://127.0.0.1:8460";
        handle_ = read_file(dir_ + "/handle");
        has_token_ = access((dir_ + "/auth").c_str(), R_OK) == 0 && !handle_.empty();
        worker_ = std::thread([this] { run(0); });
        sender_ = std::thread([this] { run(1); });
    }
    ~CurlApi() override {
        {
            std::lock_guard<std::mutex> l(m_);
            quit_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        if (sender_.joinable()) sender_.join();
    }

    std::string server() override { std::lock_guard<std::mutex> l(m_); return server_; }
    void set_server(const std::string& url) override {
        std::string u = url;
        while (!u.empty() && u.back() == '/') u.pop_back();
        if (u.rfind("http://", 0) != 0 && u.rfind("https://", 0) != 0) u = "http://" + u;
        write_private(dir_ + "/server", u + "\n");
        std::lock_guard<std::mutex> l(m_);
        server_ = u;
    }
    bool signed_in() override { std::lock_guard<std::mutex> l(m_); return has_token_; }
    std::string handle() override { std::lock_guard<std::mutex> l(m_); return handle_; }
    void sign_in(const std::string& handle, const std::string& token) override {
        // the token only ever lives in this file (mode 0600); curl reads the header from it
        write_private(dir_ + "/auth", "Authorization: Bearer " + token + "\n");
        write_private(dir_ + "/handle", handle + "\n");
        std::lock_guard<std::mutex> l(m_);
        handle_ = handle;
        has_token_ = true;
    }
    std::string device() override { return read_file(dir_ + "/model"); }
    std::string device_code() override { return dev::device_code(device_id_); }
    void set_device(const std::string& name) override { write_private(dir_ + "/model", name + "\n"); }
    std::string token() override {
        const std::string h = read_file(dir_ + "/auth");
        const std::string pre = "Authorization: Bearer ";
        return h.rfind(pre, 0) == 0 ? h.substr(pre.size()) : "";
    }
    void set_handle(const std::string& handle) override {
        write_private(dir_ + "/handle", handle + "\n");
        std::lock_guard<std::mutex> l(m_);
        handle_ = handle;
    }
    void sign_out() override {
        unlink((dir_ + "/auth").c_str());
        unlink((dir_ + "/handle").c_str());
        std::lock_guard<std::mutex> l(m_);
        handle_.clear();
        has_token_ = false;
    }

    void feed(int before, const std::string& user) override {
        Job j{Req::Feed, before, "GET", "/api/feed?limit=12", {}, {}, {}, {}, {}};
        if (before > 0) j.path += "&before=" + std::to_string(before);
        if (!user.empty()) j.path += "&user=" + pct(user);
        push(j);
    }
    void feed_memories(int before) override {
        Job j{Req::Feed, before, "GET", "/api/memories?limit=12", {}, {}, {}, {}, {}};
        if (before > 0) j.path += "&before=" + std::to_string(before);
        push(j);
    }
    void feed_following(int before) override {
        Job j{Req::Feed, before, "GET", "/api/feed?limit=12&following=1", {}, {}, {}, {}, {}};
        if (before > 0) j.path += "&before=" + std::to_string(before);
        push(j);
    }
    void follow_list(const std::string& handle, const std::string& kind, const std::string& after, int serial) override {
        Job j{Req::FollowList, serial, "GET", "/api/users/" + pct(handle) + "/" + kind + "?limit=20", {}, {}, {}, {}, {}};
        if (!after.empty()) j.path += "&after=" + pct(after);
        push(j);
    }
    void users(const std::string& q) override { push({Req::Users, 0, "GET", "/api/users?limit=20&q=" + pct(q), {}, {}, q, {}, {}}); }
    void user(const std::string& handle) override { push({Req::User, 0, "GET", "/api/users/" + pct(handle), {}, {}, handle, {}, {}}); }
    void follow(const std::string& handle, bool on) override {
        push({Req::Follow, 0, "POST", "/api/users/" + pct(handle) + "/follow", on ? "{\"on\":true}" : "{\"on\":false}", {}, handle, {}, {}});
    }
    void egg() override { push({Req::Egg, 0, "GET", "/api/egg", {}, {}, {}, {}, {}}); }
    void drop_info() override { push({Req::DropInfo, 0, "GET", "/api/drop", {}, {}, {}, {}, {}}); }
    void app_info() override { push({Req::AppInfo, 0, "GET", "/api/app", {}, {}, {}, {}, {}}); }
    void drop_open(bool pay) override {
        push({Req::DropOpen, 0, "POST", "/api/drop", pay ? "{\"pay\":true}" : "{}", {}, {}, {}, {}});
    }
    void me_set(const std::string& json) override { push({Req::MeSet, 0, "POST", "/api/me", json, {}, {}, {}, {}}); }
    void post(int id) override { push({Req::Post, id, "GET", "/api/posts/" + std::to_string(id), {}, {}, {}, {}, {}}); }
    void image(int id, const char* size) override {
        Job j{Req::Image, id, "GET", "/img/" + std::to_string(id) + "/" + size + ".jpg", {}, {}, size, {}, {}};
        j.save_to = cache_ + "/" + std::to_string(id) + "-" + size + ".jpg";
        push(j);
    }
    void like(int id, bool on) override {
        push({Req::Like, id, "POST", "/api/posts/" + std::to_string(id) + "/like", on ? "{\"on\":true}" : "{\"on\":false}", {}, {}, {}, {}});
    }
    void comment(int id, const std::string& text) override {
        push({Req::Comment, id, "POST", "/api/posts/" + std::to_string(id) + "/comments", "{\"text\":\"" + json_escape(text) + "\"}", {}, {}, {}, {}});
    }
    void report(int id, const std::string& reason) override {
        push({Req::Report, id, "POST", "/api/posts/" + std::to_string(id) + "/report", "{\"reason\":\"" + json_escape(reason) + "\"}", {}, {}, {}, {}});
    }
    void remove(int id) override { push({Req::Delete, id, "DELETE", "/api/posts/" + std::to_string(id), {}, {}, {}, {}, {}}); }
    void sign_up(const std::string& handle) override {
        push({Req::Register, 0, "POST", "/api/register", "{\"handle\":\"" + json_escape(handle) + "\"}", {}, handle, {}, {}});
    }
    void upload(const std::string& jpeg_path, const std::string& caption, const std::string& edit) override {
        Job j{Req::Upload, 0, "POST", "/api/posts", {}, jpeg_path, {}, {}, {}};
        j.headers = {"Content-Type: image/jpeg", "X-Caption: " + pct(caption)};
        if (!edit.empty()) j.headers.push_back("X-Edit: " + edit);
        const std::string dev = device();
        if (!dev.empty()) j.headers.push_back("X-Device: " + dev);
        push(j);
    }
    void guidelines() override { push({Req::Guidelines, 0, "GET", "/api/guidelines", {}, {}, {}, {}, {}}); }
    void streak() override { push({Req::Streak, 0, "GET", "/api/streak", {}, {}, {}, {}, {}}); }
    void me() override { push({Req::Me, 0, "GET", "/api/me", {}, {}, {}, {}, {}}); }
    void reactions(const std::string& handle, const std::string& ids) override {
        push({Req::Reactions, 0, "GET", "/api/messages/" + pct(handle) + "/reactions?ids=" + ids, {}, {}, handle, {}, {}});
    }
    void react(int id, const std::string& reaction) override {
        push({Req::React, id, "POST", "/api/messages/" + std::to_string(id) + "/reaction", "{\"reaction\":\"" + reaction + "\"}", {}, {}, {}, {}});
    }
    void chats() override { push({Req::Chats, 0, "GET", "/api/messages", {}, {}, {}, {}, {}}); }
    void groups() override { push({Req::Groups, 0, "GET", "/api/groups", {}, {}, {}, {}, {}}); }
    void group_chat(int id, int before) override {
        Job j{Req::GroupChat, before, "GET", "/api/groups/" + std::to_string(id) + "/messages?limit=50", {}, {}, std::to_string(id), {}, {}};
        if (before > 0) j.path += "&before=" + std::to_string(before);
        push(j);
    }
    void group_send(int id, const std::string& text) override {
        push({Req::GroupSend, id, "POST", "/api/groups/" + std::to_string(id) + "/messages", "{\"text\":\"" + json_escape(text) + "\"}", {}, std::to_string(id), {}, {}});
    }
    void group_create(const std::string& name, const std::vector<std::string>& members) override {
        std::string list;
        for (const auto& m : members) list += (list.empty() ? "\"" : ",\"") + json_escape(m) + "\"";
        push({Req::GroupCreate, 0, "POST", "/api/groups", "{\"name\":\"" + json_escape(name) + "\",\"members\":[" + list + "]}", {}, {}, {}, {}});
    }
    void group_leave(int id) override { push({Req::GroupLeave, id, "POST", "/api/groups/" + std::to_string(id) + "/leave", "{}", {}, {}, {}, {}}); }
    void chat(const std::string& handle, int before) override {
        Job j{Req::Chat, before, "GET", "/api/messages/" + pct(handle) + "?limit=50", {}, {}, handle, {}, {}};
        if (before > 0) j.path += "&before=" + std::to_string(before);
        push(j);
    }
    void send_message(const std::string& handle, const std::string& text) override {
        push({Req::Send, 0, "POST", "/api/messages/" + pct(handle), "{\"text\":\"" + json_escape(text) + "\"}", {}, handle, {}, {}});
    }
    void report_message(int id, const std::string& reason) override {
        push({Req::MsgReport, id, "POST", "/api/messages/" + std::to_string(id) + "/report", "{\"reason\":\"" + json_escape(reason) + "\"}", {}, {}, {}, {}});
    }
    void block(const std::string& handle, bool on) override {
        push({Req::Block, 0, "POST", "/api/users/" + pct(handle) + "/block", on ? "{\"on\":true}" : "{\"on\":false}", {}, handle, {}, {}});
    }
    void login_approve(const std::string& login_id) override {
        push({Req::LoginApprove, 0, "POST", "/api/login/approve", "{\"id\":\"" + json_escape(login_id) + "\"}", {}, login_id, {}, {}});
    }

    void key_check(const std::string& key) override {
        Job j{Req::KeyCheck, 0, "GET", "/api/me", {}, {}, key, {}, {}};
        j.headers = {"Authorization: Bearer " + key};
        push(j);
    }
    void login_start() override { push({Req::LoginStart, 0, "POST", "/api/login/start", {}, {}, {}, {}, {}}); }
    void login_poll(const std::string& id, const std::string& secret) override {
        push({Req::LoginPoll, 0, "GET", "/api/login/poll?id=" + pct(id) + "&secret=" + pct(secret), {}, {}, id, {}, {}});
    }

    bool take(Answer& out) override {
        std::lock_guard<std::mutex> l(m_);
        if (done_.empty()) return false;
        out = std::move(done_.front());
        done_.pop_front();
        return true;
    }
    bool busy(Req kind) override {
        std::lock_guard<std::mutex> l(m_);
        for (int lane = 0; lane < 2; ++lane) {
            if (running_[lane] && running_kind_[lane] == kind) return true;
            for (const auto& j : jobs_[lane]) if (j.kind == kind) return true;
        }
        return false;
    }

private:
    // Two lanes, each with its own thread: what the person sends (photos, comments, messages) goes
    // in the background on lane 1, so a photo taking a minute to upload never holds up the feed,
    // pictures and everything else on lane 0. Each lane keeps its own order.
    static int lane_of(Req k) { return k == Req::Upload || k == Req::Comment || k == Req::Send || k == Req::GroupSend ? 1 : 0; }

    void push(const Job& j) {
        {
            std::lock_guard<std::mutex> l(m_);
            auto& q = jobs_[lane_of(j.kind)];
            // the same picture is not fetched twice at once
            if (j.kind == Req::Image) for (const auto& o : q) if (o.kind == Req::Image && o.save_to == j.save_to) return;
            q.push_back(j);
        }
        cv_.notify_all();
    }

    void run(int lane) {
        // On every start, ask the pointer where the server lives before the first request: the
        // tunnel's address changes whenever the Pi or the tunnel restarts. Lane 1 waits for this
        // so nothing is sent to an old address. A server given in ZERO_IMX_SERVER is kept as is.
        if (lane == 0) {
            std::string current;
            { std::lock_guard<std::mutex> l(m_); current = server_; }
            if (!server_from_env_) find_server(current);
            { std::lock_guard<std::mutex> l(m_); checked_ = true; }
            cv_.notify_all();
        }
        for (;;) {
            Job j;
            std::string base;
            bool auth;
            {
                std::unique_lock<std::mutex> l(m_);
                running_[lane] = false;
                cv_.wait(l, [this, lane] { return quit_ || (checked_ && !jobs_[lane].empty()); });
                if (quit_) return;
                j = jobs_[lane].front();
                jobs_[lane].pop_front();
                running_[lane] = true;
                running_kind_[lane] = j.kind;
                base = server_;
                auth = has_token_;
            }
            Answer a;
            a.kind = j.kind;
            a.id = j.id;
            a.tag = j.tag;
            if (j.kind == Req::Image && access(j.save_to.c_str(), R_OK) == 0) {   // already here
                a.http = 200;
                a.body = j.save_to;
            } else {
                std::vector<std::string> argv = {"curl", "-s", "--connect-timeout", "8", "-m", j.kind == Req::Upload ? "120" : "30",
                                                 "-X", j.method, "-w", "\n%{http_code}"};
                if (j.save_to.empty()) argv.push_back("--compressed");   // JSON answers come gzipped (pictures are JPEG already)
                if (auth && j.kind != Req::Register) { argv.push_back("-H"); argv.push_back("@" + dir_ + "/auth"); }
                for (const auto& h : j.headers) { argv.push_back("-H"); argv.push_back(h); }
                if (!device_id_.empty()) { argv.push_back("-H"); argv.push_back("X-Device-Id: " + device_id_); }
                if (!j.json.empty()) { argv.insert(argv.end(), {"-H", "Content-Type: application/json", "--data-binary", j.json}); }
                if (!j.file.empty()) { argv.insert(argv.end(), {"--data-binary", "@" + j.file}); }
                const std::string tmp = j.save_to.empty() ? "" : j.save_to + ".part";
                if (!tmp.empty()) { argv.insert(argv.end(), {"-o", tmp}); }
                argv.push_back(base + j.path);
                std::string out = capture(argv);
                size_t nl = out.rfind('\n');
                a.http = nl == std::string::npos ? 0 : std::atoi(out.c_str() + nl + 1);
                // The server has moved? (no answer at all, or the tunnel's own "nobody home" pages.)
                // Ask the pointer where it lives now, and if that place answers as Zero IMX, go there.
                a.uncertain = uncertain_write(j.method, a.http);
                recover_request(j.method, a.http,
                    [&] { return find_server(base); },
                    [&](const std::string& moved) {
                        if (!tmp.empty()) unlink(tmp.c_str());
                        argv.back() = moved + j.path;
                        out = capture(argv);
                        nl = out.rfind('\n');
                        a.http = nl == std::string::npos ? 0 : std::atoi(out.c_str() + nl + 1);
                    });
                a.body = nl == std::string::npos ? "" : out.substr(0, nl);
                if (!tmp.empty()) {
                    if (a.http == 200 && rename(tmp.c_str(), j.save_to.c_str()) == 0) a.body = j.save_to;
                    else { unlink(tmp.c_str()); a.body.clear(); if (a.http == 200) a.http = 0; }
                }
            }
            std::lock_guard<std::mutex> l(m_);
            done_.push_back(std::move(a));
        }
    }

    // Where the server lives now, per the pointer (a tiny text file at an address that never
    // changes; its first line is the server's address). "" = no pointer, same place, or not a
    // Zero IMX server. Only https addresses are accepted: the account key is sent there.
    // Runs on the worker thread; asked at most once a minute.
    std::string find_server(const std::string& current) {
        std::lock_guard<std::mutex> one_at_a_time(find_m_);     // both lanes may ask at once
        std::string pointer = read_file("/etc/zero-imx-pointer.conf");
        if (pointer.empty()) pointer = kDefaultPointer;   // packages since 0.12.3 shipped no pointer file
        bool test = false;
        if (const char* e = std::getenv("ZERO_IMX_POINTER"); e && *e) { pointer = e; test = true; }
        if (pointer.empty()) return "";
        const time_t now = time(nullptr);
        if (now - pointer_asked_ < 60) return "";
        pointer_asked_ = now;
        if (!test && pointer.rfind("https://", 0) != 0) return "";
        // raw.githubusercontent.com is a CDN that can hand out the old copy for ~5 minutes after
        // the pointer changes. GitHub's API serves the same file fresh, so it is asked first; the
        // plain pointer stays as the fallback (the API allows 60 unsigned asks an hour per address).
        std::vector<std::vector<std::string>> asks;
        if (const std::string api = github_api_url(pointer); !api.empty())
            asks.push_back({"curl", "-s", "-L", "--connect-timeout", "8", "-m", "15", "--max-filesize", "2000",
                            "-H", "Accept: application/vnd.github.raw", "-H", "X-GitHub-Api-Version: 2022-11-28", api});
        asks.push_back({"curl", "-s", "-L", "--connect-timeout", "8", "-m", "15", "--max-filesize", "2000", pointer});
        std::string tried;
        for (const auto& ask : asks) {
            std::string got = capture(ask);
            got = got.substr(0, got.find_first_of("\r\n"));
            while (!got.empty() && (got.back() == '/' || got.back() == ' ')) got.pop_back();
            if (got.size() < 12 || got.size() > 200 || got == current || got == tried) continue;
            if (got.rfind("https://", 0) != 0 && !(test && got.rfind("http://", 0) == 0)) continue;
            bool clean = true;
            for (char c : got)
                if (!(std::isalnum(static_cast<unsigned char>(c)) || std::strchr(":/.-_", c))) clean = false;
            if (!clean) continue;
            tried = got;
            const std::string probe = capture({"curl", "-s", "--connect-timeout", "8", "-m", "15", "-w", "\n%{http_code}", got + "/api/guidelines"});
            if (probe.size() < 5 || probe.substr(probe.size() - 4) != "\n200" || probe.find("ZERO IMX") == std::string::npos) continue;
            write_private(dir_ + "/server", got + "\n");
            std::lock_guard<std::mutex> l(m_);
            server_ = got;
            return got;
        }
        return "";
    }

    // https://raw.githubusercontent.com/OWNER/REPO/BRANCH/PATH → the API address of the same file
    // ("" for any other kind of pointer).
    static std::string github_api_url(const std::string& pointer) {
        static const std::string raw = "https://raw.githubusercontent.com/";
        if (pointer.rfind(raw, 0) != 0) return "";
        std::vector<std::string> parts;
        size_t at = raw.size();
        for (int i = 0; i < 3; ++i) {
            const size_t slash = pointer.find('/', at);
            if (slash == std::string::npos || slash == at) return "";
            parts.push_back(pointer.substr(at, slash - at));
            at = slash + 1;
        }
        const std::string path = pointer.substr(at);
        if (path.empty() || path.find('?') != std::string::npos) return "";
        return "https://api.github.com/repos/" + parts[0] + "/" + parts[1] + "/contents/" + path + "?ref=" + parts[2];
    }
    time_t pointer_asked_{0};

    std::string dir_, cache_, server_, handle_;
    bool has_token_{false};
    std::string device_id_;
    std::mutex m_;
    std::condition_variable cv_;
    std::mutex find_m_;
    std::deque<Job> jobs_[2];
    std::deque<Answer> done_;
    bool quit_{false}, running_[2]{false, false};
    bool checked_{false};          // the start-up pointer check is done (lanes wait for it)
    bool server_from_env_{false};  // ZERO_IMX_SERVER set: never move away from it
    static constexpr const char* kDefaultPointer =
        "https://raw.githubusercontent.com/sl01220/zero-imx-address/main/server.txt";
    Req running_kind_[2]{Req::Feed, Req::Feed};
    std::thread worker_, sender_;
};

}  // namespace

std::unique_ptr<Api> make_api() { return std::make_unique<CurlApi>(); }

}  // namespace imx
