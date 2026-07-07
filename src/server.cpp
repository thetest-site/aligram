// aligram — an Instagram-style social app, backend written in C++
#include "httplib.h"
#include "json.hpp"
#include "sha256.h"
#include <sqlite3.h>
#include <iostream>
#include <mutex>
#include <unordered_map>
#include <random>
#include <fstream>
#include <sstream>
#include <ctime>
#include <filesystem>

using json = nlohmann::json;
namespace fs = std::filesystem;

static sqlite3 *db = nullptr;
static std::mutex db_mutex;

// token -> user_id (in-memory session table)
static std::unordered_map<std::string, int> sessions;
static std::mutex session_mutex;

// ---------- utility ----------

std::string random_hex(int bytes) {
    static std::random_device rd;
    static std::mt19937_64 gen(rd());
    std::uniform_int_distribution<int> dist(0, 255);
    std::ostringstream oss;
    for (int i = 0; i < bytes; i++)
        oss << std::hex << std::setw(2) << std::setfill('0') << dist(gen);
    return oss.str();
}

std::string now_iso() {
    time_t t = time(nullptr);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", gmtime(&t));
    return std::string(buf);
}

std::string hash_password(const std::string &pass, const std::string &salt) {
    return SHA256::hash(salt + ":" + pass);
}

void exec_sql(const std::string &sql) {
    char *err = nullptr;
    if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err) != SQLITE_OK) {
        std::cerr << "SQL error: " << (err ? err : "?") << " in: " << sql << "\n";
        sqlite3_free(err);
    }
}

void init_db(const std::string &path) {
    sqlite3_open(path.c_str(), &db);
    exec_sql("PRAGMA journal_mode=WAL;");
    exec_sql(R"(CREATE TABLE IF NOT EXISTS users (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        username TEXT UNIQUE NOT NULL,
        full_name TEXT DEFAULT '',
        password_hash TEXT NOT NULL,
        salt TEXT NOT NULL,
        bio TEXT DEFAULT '',
        avatar_url TEXT DEFAULT '',
        created_at TEXT
    );)");
    exec_sql(R"(CREATE TABLE IF NOT EXISTS posts (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        user_id INTEGER NOT NULL,
        image_url TEXT NOT NULL,
        caption TEXT DEFAULT '',
        created_at TEXT
    );)");
    exec_sql(R"(CREATE TABLE IF NOT EXISTS likes (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        post_id INTEGER NOT NULL,
        user_id INTEGER NOT NULL,
        UNIQUE(post_id, user_id)
    );)");
    exec_sql(R"(CREATE TABLE IF NOT EXISTS comments (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        post_id INTEGER NOT NULL,
        user_id INTEGER NOT NULL,
        text TEXT NOT NULL,
        created_at TEXT
    );)");
    exec_sql(R"(CREATE TABLE IF NOT EXISTS follows (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        follower_id INTEGER NOT NULL,
        following_id INTEGER NOT NULL,
        UNIQUE(follower_id, following_id)
    );)");
}

// ---------- small query helpers ----------

struct Row { std::unordered_map<std::string, std::string> cols; };

std::vector<Row> query(const std::string &sql, std::vector<std::string> params = {}) {
    std::lock_guard<std::mutex> lock(db_mutex);
    std::vector<Row> results;
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "prepare failed: " << sqlite3_errmsg(db) << " sql=" << sql << "\n";
        return results;
    }
    for (size_t i = 0; i < params.size(); i++)
        sqlite3_bind_text(stmt, (int)i + 1, params[i].c_str(), -1, SQLITE_TRANSIENT);

    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        Row row;
        int ncols = sqlite3_column_count(stmt);
        for (int i = 0; i < ncols; i++) {
            const char *name = sqlite3_column_name(stmt, i);
            const unsigned char *text = sqlite3_column_text(stmt, i);
            row.cols[name] = text ? reinterpret_cast<const char*>(text) : "";
        }
        results.push_back(row);
    }
    sqlite3_finalize(stmt);
    return results;
}

bool exec_params(const std::string &sql, std::vector<std::string> params, long long *last_id = nullptr) {
    std::lock_guard<std::mutex> lock(db_mutex);
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "prepare failed: " << sqlite3_errmsg(db) << "\n";
        return false;
    }
    for (size_t i = 0; i < params.size(); i++)
        sqlite3_bind_text(stmt, (int)i + 1, params[i].c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (last_id) *last_id = sqlite3_last_insert_rowid(db);
    return rc == SQLITE_DONE;
}

// ---------- auth helpers ----------

int get_user_id_from_request(const httplib::Request &req) {
    auto it = req.headers.find("Cookie");
    std::string token;
    if (it != req.headers.end()) {
        std::string cookies = it->second;
        size_t pos = cookies.find("session=");
        if (pos != std::string::npos) {
            size_t start = pos + 8;
            size_t end = cookies.find(';', start);
            token = cookies.substr(start, end == std::string::npos ? std::string::npos : end - start);
        }
    }
    if (token.empty()) return -1;
    std::lock_guard<std::mutex> lock(session_mutex);
    auto sit = sessions.find(token);
    if (sit == sessions.end()) return -1;
    return sit->second;
}

json user_json(const Row &u, int viewer_id = -1) {
    long long uid = std::stoll(u.cols.at("id"));
    auto followers = query("SELECT COUNT(*) as c FROM follows WHERE following_id=?", {u.cols.at("id")});
    auto following = query("SELECT COUNT(*) as c FROM follows WHERE follower_id=?", {u.cols.at("id")});
    auto posts = query("SELECT COUNT(*) as c FROM posts WHERE user_id=?", {u.cols.at("id")});
    bool is_following = false;
    if (viewer_id > 0) {
        auto r = query("SELECT id FROM follows WHERE follower_id=? AND following_id=?",
                        {std::to_string(viewer_id), u.cols.at("id")});
        is_following = !r.empty();
    }
    return json{
        {"id", uid},
        {"username", u.cols.at("username")},
        {"full_name", u.cols.at("full_name")},
        {"bio", u.cols.at("bio")},
        {"avatar_url", u.cols.at("avatar_url")},
        {"followers", followers.empty() ? 0 : std::stoi(followers[0].cols["c"])},
        {"following", following.empty() ? 0 : std::stoi(following[0].cols["c"])},
        {"post_count", posts.empty() ? 0 : std::stoi(posts[0].cols["c"])},
        {"is_following", is_following},
        {"is_me", viewer_id > 0 && viewer_id == uid}
    };
}

json post_json(const Row &p, int viewer_id) {
    auto u = query("SELECT * FROM users WHERE id=?", {p.cols.at("user_id")});
    auto likes = query("SELECT COUNT(*) as c FROM likes WHERE post_id=?", {p.cols.at("id")});
    auto comments = query("SELECT COUNT(*) as c FROM comments WHERE post_id=?", {p.cols.at("id")});
    bool liked = false;
    if (viewer_id > 0) {
        auto r = query("SELECT id FROM likes WHERE post_id=? AND user_id=?",
                        {p.cols.at("id"), std::to_string(viewer_id)});
        liked = !r.empty();
    }
    json author = nullptr;
    if (!u.empty()) {
        author = {
            {"username", u[0].cols.at("username")},
            {"full_name", u[0].cols.at("full_name")},
            {"avatar_url", u[0].cols.at("avatar_url")}
        };
    }
    return json{
        {"id", std::stoll(p.cols.at("id"))},
        {"user_id", std::stoll(p.cols.at("user_id"))},
        {"image_url", p.cols.at("image_url")},
        {"caption", p.cols.at("caption")},
        {"created_at", p.cols.at("created_at")},
        {"like_count", likes.empty() ? 0 : std::stoi(likes[0].cols["c"])},
        {"comment_count", comments.empty() ? 0 : std::stoi(comments[0].cols["c"])},
        {"liked_by_me", liked},
        {"author", author}
    };
}

void send_json(httplib::Response &res, const json &j, int status = 200) {
    res.status = status;
    res.set_content(j.dump(), "application/json");
}

void send_error(httplib::Response &res, int status, const std::string &msg) {
    send_json(res, json{{"error", msg}}, status);
}

std::string save_upload_file(const httplib::FormData &file, const std::string &prefix) {
    std::string ext = ".jpg";
    auto dot = file.filename.find_last_of('.');
    if (dot != std::string::npos) ext = file.filename.substr(dot);
    if (ext.size() > 5 || ext.size() < 2) ext = ".jpg";
    std::string fname = prefix + "_" + random_hex(8) + ext;
    std::string path = "uploads/" + fname;
    std::ofstream out(path, std::ios::binary);
    out.write(file.content.data(), file.content.size());
    out.close();
    return "/uploads/" + fname;
}

int main(int argc, char **argv) {
    fs::create_directories("uploads");
    fs::create_directories("data");
    init_db("data/aligram.db");

    httplib::Server svr;

    // ---------------- static frontend ----------------
    svr.set_mount_point("/", "./public");
    svr.set_mount_point("/uploads", "./uploads");

    // ---------------- auth ----------------

    svr.Post("/api/register", [](const httplib::Request &req, httplib::Response &res) {
        json body;
        try { body = json::parse(req.body); } catch (...) { return send_error(res, 400, "Invalid JSON"); }
        std::string username = body.value("username", "");
        std::string password = body.value("password", "");
        std::string full_name = body.value("full_name", "");
        if (username.size() < 3 || password.size() < 4)
            return send_error(res, 400, "Username must be 3+ chars and password 4+ chars");
        auto existing = query("SELECT id FROM users WHERE username=?", {username});
        if (!existing.empty()) return send_error(res, 409, "Username already taken");

        std::string salt = random_hex(8);
        std::string hash = hash_password(password, salt);
        long long uid;
        exec_params("INSERT INTO users (username, full_name, password_hash, salt, created_at) VALUES (?,?,?,?,?)",
                     {username, full_name, hash, salt, now_iso()}, &uid);

        std::string token = random_hex(24);
        { std::lock_guard<std::mutex> lock(session_mutex); sessions[token] = (int)uid; }
        res.set_header("Set-Cookie", "session=" + token + "; Path=/; HttpOnly; SameSite=Lax");
        auto u = query("SELECT * FROM users WHERE id=?", {std::to_string(uid)});
        send_json(res, json{{"user", user_json(u[0], (int)uid)}});
    });

    svr.Post("/api/login", [](const httplib::Request &req, httplib::Response &res) {
        json body;
        try { body = json::parse(req.body); } catch (...) { return send_error(res, 400, "Invalid JSON"); }
        std::string username = body.value("username", "");
        std::string password = body.value("password", "");
        auto u = query("SELECT * FROM users WHERE username=?", {username});
        if (u.empty()) return send_error(res, 401, "Invalid username or password");
        std::string hash = hash_password(password, u[0].cols.at("salt"));
        if (hash != u[0].cols.at("password_hash")) return send_error(res, 401, "Invalid username or password");

        std::string token = random_hex(24);
        int uid = std::stoi(u[0].cols.at("id"));
        { std::lock_guard<std::mutex> lock(session_mutex); sessions[token] = uid; }
        res.set_header("Set-Cookie", "session=" + token + "; Path=/; HttpOnly; SameSite=Lax");
        send_json(res, json{{"user", user_json(u[0], uid)}});
    });

    svr.Post("/api/logout", [](const httplib::Request &req, httplib::Response &res) {
        auto it = req.headers.find("Cookie");
        if (it != req.headers.end()) {
            std::string cookies = it->second;
            size_t pos = cookies.find("session=");
            if (pos != std::string::npos) {
                size_t start = pos + 8;
                size_t end = cookies.find(';', start);
                std::string token = cookies.substr(start, end == std::string::npos ? std::string::npos : end - start);
                std::lock_guard<std::mutex> lock(session_mutex);
                sessions.erase(token);
            }
        }
        res.set_header("Set-Cookie", "session=; Path=/; Max-Age=0");
        send_json(res, json{{"ok", true}});
    });

    svr.Get("/api/me", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Not logged in");
        auto u = query("SELECT * FROM users WHERE id=?", {std::to_string(uid)});
        if (u.empty()) return send_error(res, 401, "Not logged in");
        send_json(res, json{{"user", user_json(u[0], uid)}});
    });

    // ---------------- feed & posts ----------------

    svr.Get("/api/feed", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        int limit = 30, offset = 0;
        if (req.has_param("limit")) limit = std::stoi(req.get_param_value("limit"));
        if (req.has_param("offset")) offset = std::stoi(req.get_param_value("offset"));
        auto posts = query("SELECT * FROM posts ORDER BY id DESC LIMIT ? OFFSET ?",
                            {std::to_string(limit), std::to_string(offset)});
        json arr = json::array();
        for (auto &p : posts) arr.push_back(post_json(p, uid));
        send_json(res, json{{"posts", arr}});
    });

    svr.Post("/api/posts", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in to post");
        if (!req.form.has_file("image")) return send_error(res, 400, "Image file is required");
        auto file = req.form.get_file("image");
        std::string caption = req.form.has_field("caption") ? req.form.get_field("caption") : "";
        std::string url = save_upload_file(file, "post");
        long long pid;
        exec_params("INSERT INTO posts (user_id, image_url, caption, created_at) VALUES (?,?,?,?)",
                     {std::to_string(uid), url, caption, now_iso()}, &pid);
        auto p = query("SELECT * FROM posts WHERE id=?", {std::to_string(pid)});
        send_json(res, json{{"post", post_json(p[0], uid)}}, 201);
    });

    svr.Get(R"(/api/posts/(\d+))", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        std::string id = req.matches[1];
        auto p = query("SELECT * FROM posts WHERE id=?", {id});
        if (p.empty()) return send_error(res, 404, "Post not found");
        send_json(res, json{{"post", post_json(p[0], uid)}});
    });

    svr.Delete(R"(/api/posts/(\d+))", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        std::string id = req.matches[1];
        auto p = query("SELECT * FROM posts WHERE id=?", {id});
        if (p.empty()) return send_error(res, 404, "Post not found");
        if (std::stoi(p[0].cols.at("user_id")) != uid) return send_error(res, 403, "Not your post");
        exec_params("DELETE FROM posts WHERE id=?", {id});
        exec_params("DELETE FROM likes WHERE post_id=?", {id});
        exec_params("DELETE FROM comments WHERE post_id=?", {id});
        send_json(res, json{{"ok", true}});
    });

    svr.Post(R"(/api/posts/(\d+)/like)", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        std::string id = req.matches[1];
        exec_params("INSERT OR IGNORE INTO likes (post_id, user_id) VALUES (?,?)", {id, std::to_string(uid)});
        auto p = query("SELECT * FROM posts WHERE id=?", {id});
        if (p.empty()) return send_error(res, 404, "Post not found");
        send_json(res, json{{"post", post_json(p[0], uid)}});
    });

    svr.Post(R"(/api/posts/(\d+)/unlike)", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        std::string id = req.matches[1];
        exec_params("DELETE FROM likes WHERE post_id=? AND user_id=?", {id, std::to_string(uid)});
        auto p = query("SELECT * FROM posts WHERE id=?", {id});
        if (p.empty()) return send_error(res, 404, "Post not found");
        send_json(res, json{{"post", post_json(p[0], uid)}});
    });

    svr.Get(R"(/api/posts/(\d+)/comments)", [](const httplib::Request &req, httplib::Response &res) {
        std::string id = req.matches[1];
        auto comments = query("SELECT * FROM comments WHERE post_id=? ORDER BY id ASC", {id});
        json arr = json::array();
        for (auto &c : comments) {
            auto u = query("SELECT username, avatar_url FROM users WHERE id=?", {c.cols.at("user_id")});
            arr.push_back(json{
                {"id", std::stoll(c.cols.at("id"))},
                {"text", c.cols.at("text")},
                {"created_at", c.cols.at("created_at")},
                {"username", u.empty() ? "" : u[0].cols.at("username")},
                {"avatar_url", u.empty() ? "" : u[0].cols.at("avatar_url")}
            });
        }
        send_json(res, json{{"comments", arr}});
    });

    svr.Post(R"(/api/posts/(\d+)/comments)", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        std::string id = req.matches[1];
        json body;
        try { body = json::parse(req.body); } catch (...) { return send_error(res, 400, "Invalid JSON"); }
        std::string text = body.value("text", "");
        if (text.empty()) return send_error(res, 400, "Comment cannot be empty");
        exec_params("INSERT INTO comments (post_id, user_id, text, created_at) VALUES (?,?,?,?)",
                     {id, std::to_string(uid), text, now_iso()});
        auto p = query("SELECT * FROM posts WHERE id=?", {id});
        send_json(res, json{{"post", post_json(p[0], uid)}}, 201);
    });

    // ---------------- users / profiles ----------------

    svr.Get(R"(/api/users/([\w.\-]+))", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        std::string username = req.matches[1];
        auto u = query("SELECT * FROM users WHERE username=?", {username});
        if (u.empty()) return send_error(res, 404, "User not found");
        send_json(res, json{{"user", user_json(u[0], uid)}});
    });

    svr.Get(R"(/api/users/([\w.\-]+)/posts)", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        std::string username = req.matches[1];
        auto u = query("SELECT id FROM users WHERE username=?", {username});
        if (u.empty()) return send_error(res, 404, "User not found");
        auto posts = query("SELECT * FROM posts WHERE user_id=? ORDER BY id DESC", {u[0].cols.at("id")});
        json arr = json::array();
        for (auto &p : posts) arr.push_back(post_json(p, uid));
        send_json(res, json{{"posts", arr}});
    });

    svr.Post(R"(/api/users/([\w.\-]+)/follow)", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        std::string username = req.matches[1];
        auto u = query("SELECT * FROM users WHERE username=?", {username});
        if (u.empty()) return send_error(res, 404, "User not found");
        int target = std::stoi(u[0].cols.at("id"));
        if (target == uid) return send_error(res, 400, "Cannot follow yourself");
        exec_params("INSERT OR IGNORE INTO follows (follower_id, following_id) VALUES (?,?)",
                     {std::to_string(uid), std::to_string(target)});
        send_json(res, json{{"user", user_json(u[0], uid)}});
    });

    svr.Post(R"(/api/users/([\w.\-]+)/unfollow)", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        std::string username = req.matches[1];
        auto u = query("SELECT * FROM users WHERE username=?", {username});
        if (u.empty()) return send_error(res, 404, "User not found");
        int target = std::stoi(u[0].cols.at("id"));
        exec_params("DELETE FROM follows WHERE follower_id=? AND following_id=?",
                     {std::to_string(uid), std::to_string(target)});
        send_json(res, json{{"user", user_json(u[0], uid)}});
    });

    svr.Put("/api/profile", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        json body;
        try { body = json::parse(req.body); } catch (...) { return send_error(res, 400, "Invalid JSON"); }
        std::string bio = body.value("bio", "");
        std::string full_name = body.value("full_name", "");
        exec_params("UPDATE users SET bio=?, full_name=? WHERE id=?", {bio, full_name, std::to_string(uid)});
        auto u = query("SELECT * FROM users WHERE id=?", {std::to_string(uid)});
        send_json(res, json{{"user", user_json(u[0], uid)}});
    });

    svr.Post("/api/profile/avatar", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        if (uid < 0) return send_error(res, 401, "Log in required");
        if (!req.form.has_file("avatar")) return send_error(res, 400, "Avatar file is required");
        auto file = req.form.get_file("avatar");
        std::string url = save_upload_file(file, "avatar");
        exec_params("UPDATE users SET avatar_url=? WHERE id=?", {url, std::to_string(uid)});
        auto u = query("SELECT * FROM users WHERE id=?", {std::to_string(uid)});
        send_json(res, json{{"user", user_json(u[0], uid)}});
    });

    svr.Get("/api/search", [](const httplib::Request &req, httplib::Response &res) {
        int uid = get_user_id_from_request(req);
        std::string q = req.has_param("q") ? req.get_param_value("q") : "";
        json arr = json::array();
        if (!q.empty()) {
            auto users = query("SELECT * FROM users WHERE username LIKE ? OR full_name LIKE ? LIMIT 20",
                                {"%" + q + "%", "%" + q + "%"});
            for (auto &u : users) arr.push_back(user_json(u, uid));
        }
        send_json(res, json{{"users", arr}});
    });

    svr.set_default_headers({{"Access-Control-Allow-Origin", "*"}});

    int port = 8080;
    if (argc > 1) port = std::stoi(argv[1]);
    std::cout << "aligram server running on http://0.0.0.0:" << port << "\n";
    svr.listen("0.0.0.0", port);
    return 0;
}
