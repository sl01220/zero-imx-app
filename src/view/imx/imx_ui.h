// Zero IMX: photos from CardputerZero cameras. The whole app's screen logic (320x170, keys only).
#pragma once

#include "imx_api.h"
#include "lvgl.h"

#include <atomic>
#include <memory>
#include <deque>
#include <string>
#include <vector>

namespace app { class AssetManager; }
namespace velvet { class Camera; class Sound; }

namespace imx {

class QrScanner;

class ImxUI {
public:
    using QuitFn = void (*)(void* user);
    ImxUI(app::AssetManager& assets, QuitFn quit, void* quit_user);
    ~ImxUI();
    void build();
    bool handle_key(uint32_t key, bool long_pressed);
    void handle_key_release(uint32_t key);
    void set_key_layer(int) {}
    void mod_tap(int which);
    void start_autoshot(const std::string& dir);

private:
    enum class Scr { Welcome, Rules, Handle, Feed, Grid, Zoom, Comments, Camera, Review, Caption, Menu, Server, Key, About, Model, People, Profile, Style, Share, Colour, Code, Splash, Egg, Badges,
                     Scan, Approve, SignIn, KeyIn, MyCode, Chats, Chat, Edit, Fx, Drop, Streak, FollowList, GroupNew };
    struct PostItem {
        int id{0};
        std::string handle, caption, status;
        int likes{0}, comments{0};
        long created{0}, taken{0};
        std::string camera, origin, device, badge, style;
        std::string fx;                  // v1.5: the author's badge effect
        std::vector<std::string> tags;   // "dev", "tester", "ks" / "zero"
        int w{0}, h{0};
        bool liked{false};
        lv_draw_buf_t* s{nullptr};   // the small picture, once fetched
        lv_draw_buf_t* t{nullptr};   // a tiny one for the grid
        bool asked{false};
    };
    struct CommentItem { std::string handle, text, style; bool sending{false}; };
    struct Person {
        std::string handle, device, badge, style;
        std::string fx;             // v1.5: the effect on every badge beside their name ("" none)
        std::vector<std::string> tags, owned;
        int posts{0}, followers{0}, following{0};
        bool followed{false};
        int can_message{-1};        // v1.3: 1 yes, 0 they must follow me first, -1 the server did not say
        bool blocked{false};        // by me
    };
    struct FollowView {
        Person parent;
        Scr parent_back{Scr::Feed};
        std::string kind, next, error;
        std::vector<Person> users;
        int selected{0}, serial{0};
        bool loading{false};
    };
    std::vector<FollowView> follow_views_;
    int follow_serial_{0};
    void open_follow_list(const std::string& kind);
    void load_follow_list();
    void render_follow_list();
    struct MsgItem { int id{0}; std::string text, my_reaction, their_reaction, from; bool mine{false}; long created{0}; };   // from: a group message's sender
    struct ChatRow { Person with; std::string last; bool last_mine{false}; long when{0}; int unread{0}; };
    // v1.12: a group in the Messages list
    struct GroupRow { int id{0}; std::string name, last, last_from; bool last_mine{false}; long when{0}; int unread{0}, count{0}; };

    void show(Scr s);
    void chrome(const char* title);
    void hint_line(const std::vector<std::pair<const char*, const char*>>& items);
    void toast(const std::string& text, uint32_t ms = 2600);
    void render_feed();
    void render_grid();
    void render_zoom();
    void render_comments();
    void render_menu();
    void render_streak();
    void render_entry();
    void render_rules();
    void want_pictures();
    void on_answer(const Answer& a);
    void load_feed(bool more);
    void drop_posts();
    void open_camera();
    void close_camera();
    bool text_key(uint32_t key, size_t max);
    PostItem* cur() { return sel_ >= 0 && sel_ < static_cast<int>(posts_.size()) ? &posts_[sel_] : nullptr; }
    static void tick_cb(lv_timer_t* t);
    static void shot_cb(lv_timer_t* t);

    QuitFn quit_;
    void* quit_user_;
    struct { lv_font_t* big{}; lv_font_t* mid{}; lv_font_t* small{}; } f_;
    lv_obj_t* root_{};
    lv_obj_t* page_{};
    lv_obj_t* toast_{};
    lv_obj_t* toast_lbl_{};
    uint32_t toast_until_{0};
    lv_timer_t* timer_{};
    Scr scr_{Scr::Welcome};

    std::unique_ptr<Api> api_;
    std::unique_ptr<velvet::Camera> cam_;
    std::unique_ptr<velvet::Sound> sound_;

    // feed
    std::vector<PostItem> posts_;
    int sel_{0};
    bool more_{false}, feed_loading_{false}, feed_failed_{false}, mine_only_{false}, memories_{false};
    lv_obj_t* feed_img_{};
    lv_obj_t* feed_bar_{};
    lv_obj_t* feed_who_{};
    lv_obj_t* feed_cap_{};
    lv_obj_t* feed_stats_{};
    lv_obj_t* feed_count_{};
    lv_obj_t* feed_heart_{};
    // the full description: slides up over the photo (down opens it, up / ESC closes it)
    lv_obj_t* detail_{};
    bool detail_open_{false};
    int detail_top_{0};
    int slide_dir_{0};            // the next photo comes in from this side (-1 left, 1 right)
    // people, following, name styles
    std::vector<std::string> qr_;      // the one QR code on screen (rows of '0' / '1')
    lv_obj_t* qr_obj_{};
    lv_obj_t* qr_box(lv_obj_t* parent, const std::string& text, int32_t x, int32_t y, int32_t side);
    std::vector<Person> people_;
    int people_sel_{0};
    bool people_loading_{false};
    Person person_;                 // the open profile
    int profile_sel_{0};
    uint32_t streak_checked_at_{0};
    int streak_current_{0}, streak_best_{0};
    bool streak_posted_{false}, streak_loading_{false}, streak_failed_{false};
    // photos per day for the GitHub-style calendar: [0] = today, [k] = k days back (371 days)
    std::vector<uint8_t> streak_year_;
    long streak_today_{0};          // today, in days since 1970 (UTC)
    int streak_total_{0};
    bool following_{false};         // the feed shows only people you follow
    std::string my_style_;          // "", "plain", "green", "holo"
    std::vector<std::string> my_tags_;    // the badges shown after my name: "dev" if I have it, plus the one I wear
    std::vector<std::string> my_owned_;   // every badge I have
    uint32_t splash_until_{0};
    // v1.6 daily drop
    struct DropCard { std::string id, label, tier; uint32_t color{0}; };
    int drop_bits_{0}, drop_cost_{100}, drop_refund_{50}, drop_got_{0}, drop_pity_left_{-1};
    uint32_t drop_warn_at_{0};
    // v1.8: a newer version in the store, to remind about once (installing stays with the Store)
    std::string update_version_;
    bool update_told_{false};   // when "not enough BITS" was last shown on the case screen (0 = not)
    bool drop_free_{false}, drop_loaded_{false}, drop_new_{false};
    long drop_next_{0};
    int drop_state_{0};             // 0 the case, 1 asking the server, 2 the strip spins, 3 the prize
    std::vector<DropCard> drop_strip_;
    int drop_stop_{0}, drop_last_card_{-1};
    DropCard drop_prize_;
    uint32_t drop_at_{0};
    float drop_jitter_{0};
    void open_drop();
    void drop_go();
    // the controls card on the feed (any key it doesn't use)
    lv_obj_t* help_{nullptr};
    bool help_open_{false};
    void open_help();
    void close_help();
    uint32_t egg_at_{0};            // the hidden page past the last photo: when it opened
    std::string egg_code_;
    int style_sel_{0};
    // ---- v1.5: more name styles, badge effects, earned badges
    bool pick_pulse_{false};        // the colour picker chooses the "pulse" style's one colour
    std::string my_fx_, fx_before_; // my badge effect; what it was before the one just asked for
    int fx_sel_{0};
    int my_posts_{-1}, my_followers_{-1};   // for "3/10" on a badge not earned yet (-1: not known)
    std::vector<std::pair<std::string, bool>> badge_rows() const;   // the Badges list: id, mine?
    void take_me(const Person& me);
    void maybe_update(const std::string& version);
    void tick_update();
    bool pick_two_{false};          // the colour picker: one colour, or two to fade between
    int pick_hue_[2] = {30, 200};
    int pick_sel_{0};
    lv_obj_t* list_box_{};
    lv_obj_t* feed_time_{};
    lv_obj_t* feed_badge_{};
    void render_people();
    void render_profile();
    void sync_me();
    static Person person_from(const std::string& json);
    // look
    bool white_{false};
    void set_theme(bool white);
    int menu_top_{0};
    bool account_menu_{false};      // the menu shows the account's own settings
    bool renaming_{false};          // the name screen changes a name instead of making an account
    int badges_sel_{0};
    std::vector<int> menu_items() const;
    // hold ESC to quit: the bar fills while the key is held
    lv_obj_t* quit_bar_{};
    void quit_hint(bool on);
    // the photo editor (between looking at the new photo and its caption)
    struct EditSet { int b{0}, c{0}, s{0}, w{0}, ta{0}; uint32_t sh{0x808080}, hi{0x808080}; const char* look{""}; };
    EditSet edit_;
    int edit_tool_{0};            // 0 look, 1 brightness, 2 contrast, 3 colour, 4 warmth
    int edit_look_{0};
    void apply_edit_preview();
    std::string edit_header() const;
    bool original_{true};         // v1.9: signed in with the account's first key (the device that made it)
    bool kickstarter_{false};     // this unit has the Kickstarter run's compass chip (BMM150)
    int model_sel_{0};
    bool model_then_caption_{false};
    void open_detail();
    void close_detail();
    void render_detail();
    lv_obj_t* feed_batt_{};
    void update_battery();
    uint32_t batt_at_{0};
    std::string batt_text_;
    // about (the same layout as Optic Suite's credits)
    lv_obj_t* about_{};
    int about_view_{0};
    bool about_btc_{false};
    float about_qx_{18};
    lv_obj_t* feed_msg_{};
    uint32_t confirm_until_{0};
    int confirm_what_{0};

    // zoom
    lv_draw_buf_t* zoom_src_{};
    lv_draw_buf_t* zoom_out_{};
    lv_obj_t* zoom_img_{};
    lv_obj_t* zoom_info_{};
    float zoom_{1}, zx_{0.5f}, zy_{0.5f};
    int zoom_id_{0};

    // comments
    std::vector<CommentItem> comments_;
    bool comments_loading_{false};
    int comments_scroll_{0};
    lv_obj_t* com_box_{};

    // typed text (handle, caption, comment, server)
    std::string entry_;
    lv_obj_t* entry_lbl_{};
    lv_obj_t* entry_note_{};
    std::string note_;

    // camera
    lv_draw_buf_t* cam_buf_{};
    lv_obj_t* cam_img_{};
    lv_obj_t* cam_msg_{};
    std::vector<uint32_t> cam_frame_;
    bool snapping_{false}, uploading_{false}, timer_on_{false};
    // Sending shows as done at once and happens in the background (the API's send lane).
    // What is on its way, in the order it was sent, so a failure can give the words back:
    struct Outgoing { int post{0}; std::string handle; int local_id{0}; std::string text; };
    std::deque<Outgoing> out_comments_, out_msgs_;
    int out_seq_{0};                // messages on their way have ids above kSendingId, so they sort last
    std::string upload_caption_;    // the caption of the photo being sent
    bool upload_retry_{false};      // it failed: the next camera press goes back to its caption
    int timer_s_{0};          // 0 off, 3 or 10: the self-timer (T cycles it)
    int count_shown_{-1};     // the countdown number on screen, so each new second beeps once
    lv_obj_t* cam_count_box_{};
    uint32_t shoot_at_{0};        // self-timer: when the photo is taken (0: not counting)
    lv_obj_t* cam_count_{};
    lv_obj_t* grid_box_{};
    bool grid_{false};            // browsing as a grid of small pictures
    std::string only_user_;       // browsing one person's photos
    std::string photo_;

    // rules + menu
    std::vector<std::string> rules_;
    int rules_top_{0};
    bool rules_agree_{false};   // shown on the way to signing up
    lv_obj_t* rules_box_{};
    int menu_sel_{0};
    lv_obj_t* menu_box_{};

    // ---- v1.3: scanning codes, my code, messages
    std::unique_ptr<QrScanner> scanner_;
    uint32_t scan_opened_{0}, scan_note_until_{0};
    bool scan_demo_done_{false};
    std::string scan_msg_;
    void open_scan();
    void on_scanned(const std::string& text);
    void scan_message(const std::string& text);
    std::string login_id_;            // the browser sign-in being confirmed
    int approve_state_{0};            // 0 asking, 1 sending, 2 done, 3 failed
    // v1.9 signing THIS device in to an account it had: it shows a code, someone signed in approves it
    std::string signin_id_, signin_secret_, signin_code_, signin_msg_;
    int signin_state_{0};             // 0 asking for a code, 1 showing it, 2 stopped (signin_msg_ says why)
    uint32_t signin_until_{0}, signin_polled_{0};
    long signin_left_shown_{-1};
    lv_obj_t* signin_left_{nullptr};
    void start_signin();
    std::string approve_msg_;
    bool mycode_phone_{false};        // "my code" shows the link for a phone's camera instead
    Scr mycode_back_{Scr::Menu};
    int unread_{0};                   // unread messages, from GET /api/me
    int v13_{-1};                     // does the server know v1.3? -1 not asked yet
    std::string v13_error(const Answer& a, const char* fallback) const;
    Scr profile_back_{Scr::Feed};
    int profile_col_{0};              // the button row: 0 Message, 1 Follow
    std::string people_q_;            // the search to come back to
    void open_profile(const Person& who, Scr back);
    void leave_profile();
    std::vector<GroupRow> groups_;
    std::vector<std::pair<bool, int>> chat_order_;   // the Messages list, newest first: (is a group, index into groups_ or chats_)
    int group_id_{0};                 // the chat on screen is this group (0: a talk with one person)
    std::string group_name_;          // its name; also the name being typed on the New group screen
    int group_count_{0}, group_step_{0};   // people in it; New group: 0 asking the name, 1 the people
    void rebuild_chat_order();
    std::string chat_key(size_t pos) const;
    std::string shown_text(const MsgItem& m) const;
    void open_group(int id, const std::string& name, int count);
    void leave_group_key();
    std::vector<ChatRow> chats_;
    int chats_sel_{0};
    bool chats_loading_{false};
    std::string chats_note_;
    void open_chats();
    void render_chats();
    Person chat_with_;
    Scr chat_back_{Scr::Chats};
    std::vector<MsgItem> msgs_;       // oldest first
    int chat_scroll_{0};              // pixels scrolled up from the newest message
    bool chat_can_send_{true}, chat_blocked_{false}, chat_loading_{false}, chat_no_more_{false}, chat_dead_{false};
    std::string chat_note_;
    uint32_t chat_poll_at_{0};
    int chat_sel_{0};              // the selected message's id; 0 = the typing box (the default)
    bool reaction_mode_{false};    // the emoji popup over the chat (OK on a selected message)
    int reaction_target_{0}, reaction_choice_{0};
    void sync_reactions();
    void chat_show_selected();
    lv_obj_t* chat_box_{};
    lv_obj_t* chat_head_{};
    lv_obj_t* chat_count_{};
    void open_chat(const Person& who, Scr back);
    void render_chat();
    int chat_layout(std::vector<int>& top, std::vector<int>& height) const;   // returns the whole height
    int chat_report_target() const;   // the id of the lowest message of theirs on screen (0: none)
    bool add_message(const MsgItem& m);   // false if it was already there
    void save_screen(const std::string& path);
    // the report panel: red, drops down from the top; a list of reasons
    lv_obj_t* report_{};
    bool report_open_{false};
    int report_kind_{0};              // 1 a photo, 2 a message
    int report_id_{0}, report_sel_{0}, report_top_{0};
    std::string report_who_;
    void ask_report_photo();
    void open_report(int kind, int id, const std::string& who);
    void close_report();
    void render_report();
    void report_key(uint32_t key);

    // scripted screenshots
    std::string shot_dir_;
    size_t shot_step_{0};
    lv_timer_t* shot_timer_{};
};

}  // namespace imx
