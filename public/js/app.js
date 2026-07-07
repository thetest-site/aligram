(() => {
  'use strict';

  const DEFAULT_AVATAR = '/img/default-avatar.svg';
  let currentUser = null;
  let activePostId = null; // post open in detail/comments modal

  // ---------------- helpers ----------------

  async function api(path, opts = {}) {
    const res = await fetch(path, {
      credentials: 'include',
      headers: opts.body && !(opts.body instanceof FormData) ? { 'Content-Type': 'application/json' } : {},
      ...opts,
    });
    let data = null;
    try { data = await res.json(); } catch (e) { /* no body */ }
    if (!res.ok) {
      const err = new Error((data && data.error) || 'Request failed');
      err.status = res.status;
      throw err;
    }
    return data;
  }

  function avatarOr(url) { return url && url.length ? url : DEFAULT_AVATAR; }

  function timeAgo(iso) {
    const d = new Date(iso.endsWith('Z') ? iso : iso + 'Z');
    const secs = Math.floor((Date.now() - d.getTime()) / 1000);
    if (secs < 60) return 'just now';
    if (secs < 3600) return Math.floor(secs / 60) + 'm';
    if (secs < 86400) return Math.floor(secs / 3600) + 'h';
    if (secs < 604800) return Math.floor(secs / 86400) + 'd';
    return d.toLocaleDateString();
  }

  function el(id) { return document.getElementById(id); }

  // ---------------- auth screens ----------------

  el('showRegister').addEventListener('click', (e) => {
    e.preventDefault();
    el('loginForm').classList.add('hidden');
    el('registerForm').classList.remove('hidden');
    el('toRegisterText').classList.add('hidden');
    el('toLoginText').classList.remove('hidden');
  });
  el('showLogin').addEventListener('click', (e) => {
    e.preventDefault();
    el('registerForm').classList.add('hidden');
    el('loginForm').classList.remove('hidden');
    el('toLoginText').classList.add('hidden');
    el('toRegisterText').classList.remove('hidden');
  });

  el('loginForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    el('loginError').textContent = '';
    try {
      const data = await api('/api/login', {
        method: 'POST',
        body: JSON.stringify({
          username: el('loginUsername').value.trim(),
          password: el('loginPassword').value,
        }),
      });
      onAuthed(data.user);
    } catch (err) {
      el('loginError').textContent = err.message;
    }
  });

  el('registerForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    el('registerError').textContent = '';
    try {
      const data = await api('/api/register', {
        method: 'POST',
        body: JSON.stringify({
          username: el('registerUsername').value.trim(),
          password: el('registerPassword').value,
          full_name: el('registerFullName').value.trim(),
        }),
      });
      onAuthed(data.user);
    } catch (err) {
      el('registerError').textContent = err.message;
    }
  });

  el('navLogout').addEventListener('click', async () => {
    await api('/api/logout', { method: 'POST' });
    currentUser = null;
    el('appScreen').classList.add('hidden');
    el('authScreen').classList.remove('hidden');
  });

  function onAuthed(user) {
    currentUser = user;
    el('authScreen').classList.add('hidden');
    el('appScreen').classList.remove('hidden');
    el('navAvatar').src = avatarOr(user.avatar_url);
    renderMiniProfile();
    router();
  }

  // ---------------- routing ----------------

  window.addEventListener('hashchange', router);

  function router() {
    const hash = window.location.hash || '#/';
    if (hash.startsWith('#/u/')) {
      const username = decodeURIComponent(hash.slice(4));
      showProfileView(username);
    } else {
      showFeedView();
    }
  }

  function switchView(name) {
    el('feedView').classList.toggle('hidden', name !== 'feed');
    el('profileView').classList.toggle('hidden', name !== 'profile');
  }

  el('navHome').addEventListener('click', () => { window.location.hash = '#/'; });
  el('navProfile').addEventListener('click', () => { window.location.hash = '#/u/' + encodeURIComponent(currentUser.username); });
  el('navNew').addEventListener('click', openNewPostModal);

  // ---------------- feed ----------------

  async function showFeedView() {
    switchView('feed');
    await loadFeed();
    await loadSuggestions();
  }

  async function loadFeed() {
    const data = await api('/api/feed');
    const list = el('feedList');
    list.innerHTML = '';
    el('feedEmpty').classList.toggle('hidden', data.posts.length > 0);
    data.posts.forEach((p) => list.appendChild(buildPostCard(p)));
  }

  function renderMiniProfile() {
    const box = el('miniProfile');
    box.innerHTML = `
      <img src="${avatarOr(currentUser.avatar_url)}">
      <div>
        <span class="mp-username">${escapeHtml(currentUser.username)}</span><br>
        <span class="mp-name">${escapeHtml(currentUser.full_name || '')}</span>
      </div>`;
    box.style.cursor = 'pointer';
    box.onclick = () => { window.location.hash = '#/u/' + encodeURIComponent(currentUser.username); };
  }

  async function loadSuggestions() {
    // simple: search blank returns nothing; instead just hide the section gracefully
    // (search API requires a query) -- show a light placeholder instead.
    const box = el('suggestionsList');
    box.innerHTML = '<p style="color:var(--text-dim);font-size:12px;">Use the search bar above to find friends on aligram.</p>';
  }

  function buildPostCard(post) {
    const tpl = el('postCardTemplate').content.cloneNode(true);
    const card = tpl.querySelector('.post-card');
    card.dataset.postId = post.id;

    const author = post.author || { username: 'unknown', avatar_url: '' };
    const avatar = tpl.querySelector('.post-avatar');
    avatar.src = avatarOr(author.avatar_url);
    avatar.onclick = () => { window.location.hash = '#/u/' + encodeURIComponent(author.username); };

    const uname = tpl.querySelector('.post-username');
    uname.textContent = author.username;
    uname.style.cursor = 'pointer';
    uname.onclick = () => { window.location.hash = '#/u/' + encodeURIComponent(author.username); };

    tpl.querySelector('.post-time').textContent = timeAgo(post.created_at);
    tpl.querySelector('.post-image').src = post.image_url;

    const likeBtn = tpl.querySelector('.like-btn');
    const likeCount = tpl.querySelector('.like-count');
    updateLikeUI(likeBtn, likeCount, post);
    likeBtn.addEventListener('click', async () => {
      const method = post.liked_by_me ? 'unlike' : 'like';
      const data = await api(`/api/posts/${post.id}/${method}`, { method: 'POST' });
      Object.assign(post, data.post);
      updateLikeUI(likeBtn, likeCount, post);
    });

    tpl.querySelector('.caption-username').textContent = author.username;
    tpl.querySelector('.caption-text').textContent = post.caption || '';

    const viewCommentsBtn = tpl.querySelector('.view-comments-btn');
    viewCommentsBtn.textContent = post.comment_count > 0 ? `View all ${post.comment_count} comments` : 'Add a comment';
    viewCommentsBtn.addEventListener('click', () => openPostDetail(post.id));
    tpl.querySelector('.comment-btn').addEventListener('click', () => openPostDetail(post.id));

    const delBtn = tpl.querySelector('.delete-btn');
    if (currentUser && post.user_id === currentUser.id) {
      delBtn.classList.remove('hidden');
      delBtn.addEventListener('click', async () => {
        if (!confirm('Delete this post?')) return;
        await api(`/api/posts/${post.id}`, { method: 'DELETE' });
        card.remove();
      });
    }

    return tpl;
  }

  function updateLikeUI(likeBtn, likeCountEl, post) {
    likeBtn.textContent = post.liked_by_me ? '♥' : '♡';
    likeBtn.classList.toggle('liked', post.liked_by_me);
    likeCountEl.textContent = `${post.like_count} ${post.like_count === 1 ? 'like' : 'likes'}`;
  }

  function escapeHtml(str) {
    const d = document.createElement('div');
    d.textContent = str;
    return d.innerHTML;
  }

  // ---------------- post detail / comments modal ----------------

  async function openPostDetail(postId) {
    activePostId = postId;
    const data = await api(`/api/posts/${postId}`);
    renderPostDetail(data.post);
    await loadComments(postId);
    el('commentsModal').classList.remove('hidden');
  }

  function renderPostDetail(post) {
    el('detailImage').src = post.image_url;
    el('detailCaption').innerHTML = `<strong>${escapeHtml(post.author.username)}</strong> ${escapeHtml(post.caption || '')}`;
    const likeBtn = el('detailLikeBtn');
    likeBtn.textContent = post.liked_by_me ? '♥' : '♡';
    likeBtn.classList.toggle('liked', post.liked_by_me);
    el('detailLikes').innerHTML = `<strong>${post.like_count}</strong> ${post.like_count === 1 ? 'like' : 'likes'}`;
    likeBtn.onclick = async () => {
      const method = post.liked_by_me ? 'unlike' : 'like';
      const data = await api(`/api/posts/${post.id}/${method}`, { method: 'POST' });
      renderPostDetail(data.post);
      refreshFeedCard(data.post);
    };
  }

  function refreshFeedCard(post) {
    const card = document.querySelector(`.post-card[data-post-id="${post.id}"]`);
    if (!card) return;
    const likeBtn = card.querySelector('.like-btn');
    const likeCount = card.querySelector('.like-count');
    updateLikeUI(likeBtn, likeCount, post);
    const viewCommentsBtn = card.querySelector('.view-comments-btn');
    viewCommentsBtn.textContent = post.comment_count > 0 ? `View all ${post.comment_count} comments` : 'Add a comment';
  }

  async function loadComments(postId) {
    const data = await api(`/api/posts/${postId}/comments`);
    const list = el('commentsList');
    list.innerHTML = '';
    if (data.comments.length === 0) {
      list.innerHTML = '<p style="color:var(--text-dim);font-size:13px;">No comments yet.</p>';
    }
    data.comments.forEach((c) => {
      const row = document.createElement('div');
      row.className = 'comment-row';
      row.innerHTML = `<img src="${avatarOr(c.avatar_url)}"><div><span class="cr-username">${escapeHtml(c.username)}</span>${escapeHtml(c.text)}</div>`;
      list.appendChild(row);
    });
  }

  el('closeComments').addEventListener('click', () => {
    el('commentsModal').classList.add('hidden');
    activePostId = null;
  });

  el('commentForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const input = el('commentInput');
    const text = input.value.trim();
    if (!text || !activePostId) return;
    const data = await api(`/api/posts/${activePostId}/comments`, {
      method: 'POST',
      body: JSON.stringify({ text }),
    });
    input.value = '';
    await loadComments(activePostId);
    refreshFeedCard(data.post);
  });

  // ---------------- new post modal ----------------

  function openNewPostModal() {
    el('newPostForm').reset();
    el('uploadPreview').classList.add('hidden');
    el('uploadPlaceholder').classList.remove('hidden');
    el('newPostError').textContent = '';
    el('newPostModal').classList.remove('hidden');
  }
  el('closeNewPost').addEventListener('click', () => el('newPostModal').classList.add('hidden'));

  el('postImageInput').addEventListener('change', () => {
    const file = el('postImageInput').files[0];
    if (!file) return;
    const reader = new FileReader();
    reader.onload = (e) => {
      el('uploadPreview').src = e.target.result;
      el('uploadPreview').classList.remove('hidden');
      el('uploadPlaceholder').classList.add('hidden');
    };
    reader.readAsDataURL(file);
  });

  el('newPostForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const file = el('postImageInput').files[0];
    if (!file) { el('newPostError').textContent = 'Please choose an image.'; return; }
    const btn = el('submitPostBtn');
    btn.disabled = true; btn.textContent = 'Sharing...';
    try {
      const fd = new FormData();
      fd.append('image', file);
      fd.append('caption', el('postCaption').value);
      await api('/api/posts', { method: 'POST', body: fd });
      el('newPostModal').classList.add('hidden');
      if ((window.location.hash || '#/') === '#/') await loadFeed();
    } catch (err) {
      el('newPostError').textContent = err.message;
    } finally {
      btn.disabled = false; btn.textContent = 'Share';
    }
  });

  // ---------------- profile view ----------------

  async function showProfileView(username) {
    switchView('profile');
    const [{ user }, { posts }] = await Promise.all([
      api(`/api/users/${encodeURIComponent(username)}`),
      api(`/api/users/${encodeURIComponent(username)}/posts`),
    ]);
    renderProfile(user, posts);
  }

  function renderProfile(user, posts) {
    el('profileAvatar').src = avatarOr(user.avatar_url);
    el('profileUsername').textContent = user.username;
    el('profileFullName').textContent = user.full_name || '';
    el('profileBio').textContent = user.bio || '';
    el('statPosts').textContent = user.post_count;
    el('statFollowers').textContent = user.followers;
    el('statFollowing').textContent = user.following;

    const followBtn = el('followBtn');
    const editBtn = el('editProfileBtn');
    if (user.is_me) {
      followBtn.classList.add('hidden');
      editBtn.classList.remove('hidden');
      editBtn.onclick = openEditProfileModal;
    } else {
      editBtn.classList.add('hidden');
      followBtn.classList.remove('hidden');
      setFollowBtnState(followBtn, user);
      followBtn.onclick = async () => {
        const action = user.is_following ? 'unfollow' : 'follow';
        const data = await api(`/api/users/${encodeURIComponent(user.username)}/${action}`, { method: 'POST' });
        Object.assign(user, data.user);
        setFollowBtnState(followBtn, user);
        el('statFollowers').textContent = user.followers;
      };
    }

    const grid = el('profileGrid');
    grid.innerHTML = '';
    el('profileEmpty').classList.toggle('hidden', posts.length > 0);
    posts.forEach((p) => {
      const img = document.createElement('img');
      img.src = p.image_url;
      img.addEventListener('click', () => openPostDetail(p.id));
      grid.appendChild(img);
    });
  }

  function setFollowBtnState(btn, user) {
    btn.textContent = user.is_following ? 'Following' : 'Follow';
    btn.classList.toggle('following', user.is_following);
  }

  // ---------------- edit profile modal ----------------

  function openEditProfileModal() {
    el('editFullName').value = currentUser.full_name || '';
    el('editBio').value = currentUser.bio || '';
    el('editAvatarPreview').src = avatarOr(currentUser.avatar_url);
    el('editProfileModal').classList.remove('hidden');
  }
  el('closeEditProfile').addEventListener('click', () => el('editProfileModal').classList.add('hidden'));

  document.querySelector('.avatar-upload-label').addEventListener('click', (e) => {
    if (e.target.tagName !== 'INPUT') el('avatarInput').click();
  });
  el('avatarInput').addEventListener('change', async () => {
    const file = el('avatarInput').files[0];
    if (!file) return;
    const fd = new FormData();
    fd.append('avatar', file);
    const data = await api('/api/profile/avatar', { method: 'POST', body: fd });
    currentUser.avatar_url = data.user.avatar_url;
    el('editAvatarPreview').src = avatarOr(currentUser.avatar_url);
    el('navAvatar').src = avatarOr(currentUser.avatar_url);
  });

  el('editProfileForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const data = await api('/api/profile', {
      method: 'PUT',
      body: JSON.stringify({ full_name: el('editFullName').value.trim(), bio: el('editBio').value.trim() }),
    });
    currentUser = { ...currentUser, ...data.user };
    el('editProfileModal').classList.add('hidden');
    renderMiniProfile();
    showProfileView(currentUser.username);
  });

  // ---------------- search ----------------

  let searchTimer = null;
  el('searchInput').addEventListener('input', () => {
    clearTimeout(searchTimer);
    const q = el('searchInput').value.trim();
    if (!q) { el('searchResults').classList.add('hidden'); return; }
    searchTimer = setTimeout(async () => {
      const data = await api(`/api/search?q=${encodeURIComponent(q)}`);
      renderSearchResults(data.users);
    }, 250);
  });

  function renderSearchResults(users) {
    const box = el('searchResults');
    box.innerHTML = '';
    if (users.length === 0) {
      box.innerHTML = '<p style="padding:10px;color:var(--text-dim);font-size:13px;">No users found.</p>';
    } else {
      users.forEach((u) => {
        const row = document.createElement('div');
        row.className = 'search-result-item';
        row.innerHTML = `<img src="${avatarOr(u.avatar_url)}"><span>${escapeHtml(u.username)}</span>`;
        row.addEventListener('click', () => {
          box.classList.add('hidden');
          el('searchInput').value = '';
          window.location.hash = '#/u/' + encodeURIComponent(u.username);
        });
        box.appendChild(row);
      });
    }
    box.classList.remove('hidden');
  }

  document.addEventListener('click', (e) => {
    if (!el('searchWrap') && !e.target.closest('.search-wrap')) {
      el('searchResults').classList.add('hidden');
    }
  });

  // ---------------- boot ----------------

  (async function boot() {
    try {
      const data = await api('/api/me');
      onAuthed(data.user);
    } catch (e) {
      el('authScreen').classList.remove('hidden');
    }
  })();
})();
