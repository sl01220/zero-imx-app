// Talks to the Zero IMX server (see API.md) with curl, on a worker thread. The UI posts a
// request and later takes the answer; nothing here blocks the screen.
#pragma once

#include <memory>
#include <string>
#include <vector>

struct _lv_draw_buf_t;

namespace imx {

enum class Req { Feed, Post, Image, Like, Comment, Report, Register, Upload, Guidelines, Me, Delete, Users, User, Follow, MeSet, Egg,
                 Chats, Chat, Send, MsgReport, Block, LoginApprove, DropInfo, DropOpen, AppInfo, Streak, FollowList, Reactions, React,
                 LoginStart, LoginPoll, KeyCheck, Groups, GroupChat, GroupSend, GroupCreate, GroupLeave };

struct Answer {
    Req kind{};
    int id{0};          // the post it was about (or `before` for a feed page)
    int http{0};        // 0: could not reach the server
    bool uncertain{false}; // a write may have committed, but no reply was received
    std::string body;   // JSON text, or for Image the path of the cached file
    std::string tag;    // Image: the size ("s", "m"); people and messages: the handle
};

class Api {
public:
    virtual ~Api() = default;
    virtual std::string server() = 0;
    virtual void set_server(const std::string& url) = 0;
    virtual bool signed_in() = 0;
    virtual std::string handle() = 0;
    virtual void sign_in(const std::string& handle, const std::string& token) = 0;   // kept on disk
    virtual void sign_out() = 0;
    virtual void set_handle(const std::string& handle) = 0;   // after a rename: the key stays the same
    virtual std::string token() = 0;
    virtual std::string device_code() = 0;                 // v1.9: "7F3A-91C2" (Optic Bench's), "" on a PC
    virtual std::string device() = 0;                      // "KS Black", "KS Grey", "CardputerZero" or ""
    virtual void set_device(const std::string& name) = 0;  // sent with each photo   // the account's key, for signing in on the web ("" if none)

    virtual void feed(int before, const std::string& user) = 0;
    virtual void feed_memories(int before) = 0;
    virtual void feed_following(int before) = 0;                 // only people you follow
    virtual void follow_list(const std::string& handle, const std::string& kind, const std::string& after, int serial) = 0;
    virtual void users(const std::string& q) = 0;                // people whose name matches
    virtual void user(const std::string& handle) = 0;            // one person's page
    virtual void follow(const std::string& handle, bool on) = 0;
    virtual void me_set(const std::string& json) = 0;
    virtual void drop_info() = 0;                                // v1.6: BITS, free case, the pool
    virtual void drop_open(bool pay) = 0;                        // open a case (the free one, or for BITS)
    virtual void app_info() = 0;                                 // v1.8: this app's version in the store (self-update)
    virtual void egg() = 0;                                      // the code on the hidden page            // {"device":..} and / or {"style":..}
    virtual void post(int id) = 0;                               // with its comments
    virtual void image(int id, const char* size) = 0;
    virtual void like(int id, bool on) = 0;
    virtual void comment(int id, const std::string& text) = 0;
    virtual void report(int id, const std::string& reason) = 0;
    virtual void remove(int id) = 0;
    virtual void sign_up(const std::string& handle) = 0;
    // `edit`: the X-Edit settings (API.md v1.4), "" for an untouched photo
    virtual void upload(const std::string& jpeg_path, const std::string& caption, const std::string& edit = "") = 0;
    virtual void guidelines() = 0;
    // v1.3 (API.md): messages, blocking, signing a browser in
    virtual void streak() = 0;
    virtual void me() = 0;                                                  // Req::Me: my page, with "unread"
    virtual void reactions(const std::string& handle, const std::string& ids) = 0;
    virtual void react(int id, const std::string& reaction) = 0;
    virtual void chats() = 0;                                               // everyone I have messages with
    // v1.12 (API.md): group chats. Answers carry the group's id as text in `tag`.
    virtual void groups() = 0;                                              // the groups I am in
    virtual void group_chat(int id, int before) = 0;                        // id: `before` (0: the newest)
    virtual void group_send(int id, const std::string& text) = 0;
    virtual void group_create(const std::string& name, const std::vector<std::string>& members) = 0;
    virtual void group_leave(int id) = 0;
    virtual void chat(const std::string& handle, int before) = 0;           // tag: the handle; id: `before` (0: the newest)
    virtual void send_message(const std::string& handle, const std::string& text) = 0;
    virtual void report_message(int id, const std::string& reason) = 0;
    virtual void block(const std::string& handle, bool on) = 0;
    virtual void login_approve(const std::string& login_id) = 0;            // the id from an "imx:login:<id>" code, or a typed code
    // v1.9: this device asks to be signed in to an account it had (after a reflash); a signed-in
    // browser or device approves its code. Poll answers {"status":"waiting"|"expired"|"ok",...}.
    virtual void login_start() = 0;
    virtual void key_check(const std::string& key) = 0;     // GET /api/me with a typed key (tag: the key)
    virtual void login_poll(const std::string& id, const std::string& secret) = 0;

    virtual bool take(Answer& out) = 0;   // the next finished request, if any
    virtual bool busy(Req kind) = 0;      // one of this kind is queued or running
};

std::unique_ptr<Api> make_api();

// A JPEG (or PNG) file as an ARGB picture no larger than max_w x max_h, or nullptr.
_lv_draw_buf_t* load_picture(const std::string& path, int max_w, int max_h);

std::string json_escape(const std::string& s);

}  // namespace imx
