# aligram

A full-stack Instagram-style social app. Backend is written entirely in **C++** (REST API + HTTP server + SQLite storage). Frontend is HTML/CSS/vanilla JS served by the same C++ binary.

## Features

- **Accounts**: register, log in, log out, session-cookie auth (SHA-256 salted password hashing, all hand-rolled in C++ — no external auth service)
- **Feed**: chronological feed of all posts from all users
- **Posts**: upload an image with a caption (multipart upload, stored on disk)
- **Likes**: like / unlike posts, live like counts
- **Comments**: comment on posts, view comment threads
- **Profiles**: bio, full name, profile photo, post grid, follower/following counts
- **Follow system**: follow / unfollow other users
- **Search**: live search for users by username or name
- **Delete posts**: only the post's owner can delete it

## Tech stack

- **Backend**: C++17, [cpp-httplib](https://github.com/yhirose/cpp-httplib) (HTTP server), [nlohmann/json](https://github.com/nlohmann/json) (JSON), SQLite3 (C API) for storage. Both header-only libraries are vendored in `include/` so there's nothing else to install.
- **Frontend**: plain HTML/CSS/JS single-page app (no framework, no build step) in `public/`.
- **Storage**: `data/aligram.db` (SQLite file, created automatically on first run). Uploaded images are saved to `uploads/`.

## Build & run

Requirements: `g++` (C++17), `libsqlite3-dev`.

```bash
# Debian/Ubuntu, if you don't already have the sqlite3 headers:
sudo apt-get install -y libsqlite3-dev

# Build
./build.sh
# (or manually: g++ -std=c++17 -O2 -Iinclude src/server.cpp -o aligram_server -lsqlite3 -lpthread)

# Run (default port 8080, or pass your own)
./aligram_server 8080
```

Then open **http://localhost:8080** in your browser. Register an account, create a post, and explore.

To reset all data, stop the server and delete `data/aligram.db*` and the contents of `uploads/`.

## Project layout

```
aligram/
├── build.sh              # one-line build script
├── src/
│   └── server.cpp        # entire backend: routing, DB, auth, uploads
├── include/
│   ├── httplib.h          # vendored HTTP server library
│   ├── json.hpp           # vendored JSON library
│   └── sha256.h           # small SHA-256 implementation for password hashing
├── public/                # frontend, served as static files by the C++ server
│   ├── index.html
│   ├── css/style.css
│   └── js/app.js
├── data/                  # SQLite database lives here (created at runtime)
└── uploads/               # uploaded post images & avatars (created at runtime)
```

## API reference

All endpoints are JSON except image uploads, which use `multipart/form-data`. Auth uses an HTTP-only `session` cookie set on login/register.

| Method | Path | Description |
|---|---|---|
| POST | `/api/register` | `{username, password, full_name}` → creates account, logs in |
| POST | `/api/login` | `{username, password}` → logs in |
| POST | `/api/logout` | logs out |
| GET | `/api/me` | current logged-in user |
| GET | `/api/feed?limit=&offset=` | global feed, newest first |
| POST | `/api/posts` | multipart: `image` file + `caption` field |
| GET | `/api/posts/:id` | single post |
| DELETE | `/api/posts/:id` | delete post (owner only) |
| POST | `/api/posts/:id/like` / `/unlike` | toggle like |
| GET/POST | `/api/posts/:id/comments` | list / add a comment `{text}` |
| GET | `/api/users/:username` | profile info |
| GET | `/api/users/:username/posts` | a user's posts |
| POST | `/api/users/:username/follow` / `/unfollow` | toggle follow |
| PUT | `/api/profile` | `{bio, full_name}` |
| POST | `/api/profile/avatar` | multipart: `avatar` file |
| GET | `/api/search?q=` | search users |

## Notes & limitations

This is a solid, working clone covering the core Instagram loop (post → like → comment → follow → profile), built to be readable and easy to extend. It intentionally does not include stories, reels, DMs, or notifications — those are large features on their own and can be added the same way (new SQLite tables + REST routes + a bit of frontend). Sessions are stored in memory, so restarting the server logs everyone out (data itself is safe in SQLite). This is a learning/demo project, not hardened for production — before deploying publicly you'd want HTTPS, rate limiting, and stronger input validation.
