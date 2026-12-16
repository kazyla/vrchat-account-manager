(() => {
  'use strict';

  const $ = (sel, root = document) => root.querySelector(sel);
  const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

  const TOKEN_KEY = 'vrcam-session';
  let token = null;
  let idleTimer = null;
  let accounts = [];
  let selectedId = null;
  let run = { busy: false };
  let source = null;
  let editingId = null;
  let nameAccountId = null;
  const revealed = new Map(); // "id:champ" -> { value, timer }
  let totpTimer = null;
  let totpState = null; // { id, code, remaining, period, fetchedAt }

  // ---------- Réseau ----------
  async function api(method, url, body) {
    const res = await fetch('/api' + url, {
      method,
      headers: {
        'Content-Type': 'application/json',
        'X-Requested-With': 'gestionnaire',
        ...(token ? { 'X-Session-Token': token } : {}),
      },
      body: body === undefined ? undefined : JSON.stringify(body),
    });
    let data = null;
    try {
      data = await res.json();
    } catch {
      /* corps vide */
    }
    if (!res.ok) {
      if (res.status === 401 && token && url !== '/unlock') showLock((data && data.error) || 'Session expirée : saisissez à nouveau le mot de passe maître.');
      throw new Error((data && data.error) || `Erreur ${res.status}`);
    }
    return data;
  }

  function toast(message, kind = '') {
    const t = $('#toast');
    t.textContent = message;
    t.className = 'toast ' + kind;
    t.hidden = false;
    clearTimeout(toast.timer);
    toast.timer = setTimeout(() => (t.hidden = true), 6000);
  }

  // ---------- Verrouillage ----------
  async function showLock(message = '') {
    sessionStorage.removeItem(TOKEN_KEY);
    clearInterval(idleTimer);
    $('#idle-left').textContent = '';
    closeStream();
    stopTotp();
    clearReveals();
    token = null;
    $('#app').hidden = true;
    document.querySelectorAll('dialog[open]').forEach((d) => d.close());
    $('#lock').hidden = false;
    const state = await fetch('/api/state').then((r) => r.json());
    const creating = !state.exists;
    $('#lock-confirm-row').hidden = !creating;
    $('#lock-pass2').required = creating;
    $('#lock-hint').textContent = creating
      ? 'Premier lancement : choisissez un mot de passe maître (8 caractères minimum). Il chiffre tous vos comptes et ne peut pas être récupéré.'
      : 'Saisissez le mot de passe maître pour déchiffrer vos comptes.';
    $('#lock-submit').textContent = creating ? 'Créer le coffre' : 'Déverrouiller';
    $('#lock-error').textContent = message;
    $('#lock-pass').value = '';
    $('#lock-pass2').value = '';
    $('#lock-pass').focus();
  }

  $('#lock-form').addEventListener('submit', async (e) => {
    e.preventDefault();
    const creating = !$('#lock-confirm-row').hidden;
    const pass = $('#lock-pass').value;
    if (creating && pass !== $('#lock-pass2').value) {
      $('#lock-error').textContent = 'Les deux mots de passe ne correspondent pas.';
      return;
    }
    $('#lock-submit').disabled = true;
    $('#lock-error').textContent = '';
    try {
      const res = await api('POST', '/unlock', { password: pass, create: creating });
      token = res.token;
      sessionStorage.setItem(TOKEN_KEY, token); // un rechargement de la page ne redemande plus le mot de passe
      $('#lock-pass').value = '';
      $('#lock-pass2').value = '';
      $('#lock').hidden = true;
      $('#app').hidden = false;
      openStream();
      startIdlePoll();
      await loadAccounts();
    } catch (err) {
      $('#lock-error').textContent = err.message;
    } finally {
      $('#lock-submit').disabled = false;
    }
  });

  $('#btn-lock').addEventListener('click', async () => {
    try {
      await api('POST', '/lock');
    } catch {
      /* déjà verrouillé */
    }
    showLock();
  });

  // ---------- Flux d'événements ----------
  function openStream() {
    closeStream();
    $('#log').innerHTML = '';
    source = new EventSource('/api/events?token=' + encodeURIComponent(token));
    source.onmessage = (ev) => handleEvent(JSON.parse(ev.data));
  }
  function closeStream() {
    if (source) source.close();
    source = null;
  }

  function appendLog(e) {
    const box = $('#log');
    const stick = box.scrollTop + box.clientHeight >= box.scrollHeight - 30;
    const line = document.createElement('div');
    line.className = e.level;
    const time = document.createElement('span');
    time.className = 't';
    time.textContent = new Date(e.t).toLocaleTimeString('fr-FR');
    line.append(time, document.createTextNode(e.msg));
    box.append(line);
    while (box.children.length > 400) box.firstChild.remove();
    if (stick) box.scrollTop = box.scrollHeight;
  }

  function handleEvent(e) {
    switch (e.type) {
      case 'log':
        appendLog(e);
        if (calibMode()) $('#calib-live-text').textContent = e.msg; // la pop-up affiche la consigne en cours
        if (run.busy && run.kind === 'login') $('#run-step').textContent = e.msg; // le bandeau central affiche l'étape en cours
        break;
      case 'status':
        run = e;
        renderRunState();
        updateCalibMode();
        renderList();
        renderDetail();
        break;
      case 'need-code':
        $('#code-error').textContent = '';
        $('#form-code').reset();
        $('#code-text').textContent = e.kind === 'email'
          ? 'VRChat a envoyé un code à 6 chiffres par e-mail à ce compte. Saisissez-le : la séquence reprend ensuite dans le jeu.'
          : 'VRChat attend un code de double authentification, mais aucune clé OTP n\'est enregistrée pour ce compte. Saisissez le code de votre application d\'authentification.';
        $('#code-use-totp').hidden = !e.hasTotp; // clé enregistrée : on peut l'utiliser à la place
        if (!$('#dlg-code').open) $('#dlg-code').showModal();
        break;
      case 'code-received':
        if ($('#dlg-code').open) $('#dlg-code').close();
        break;
      case 'presence':
        loadAccounts();
        break;
      case 'automation-done':
        if ($('#dlg-code').open) $('#dlg-code').close();
        toast(e.message || (e.ok ? 'Terminé.' : 'Échec.'), e.ok ? 'ok' : 'error');
        loadAccounts();
        break;
      case 'calibration-done':
        // On rouvre la fenêtre de calibration pour enchaîner les étapes.
        if (!$('#dlg-calib').open) $('#dlg-calib').show();
        loadCalibration();
        break;
    }
  }

  function renderRunState() {
    $('#btn-stop').disabled = !run.busy;
    const labels = { login: 'Connexion dans le jeu en cours…', calibration: 'Calibration en cours…', test: 'Test en cours…' };
    $('#run-state').textContent = run.busy ? labels[run.kind] || 'En cours…' : '';
    // Bandeau d'arrêt au centre pendant une connexion automatique
    const login = run.busy && run.kind === 'login';
    $('#run-overlay').hidden = !login;
    if (login) {
      const a = accounts.find((x) => x.id === run.accountId);
      $('#run-title').textContent = a ? `Connexion de « ${a.nickname} » en cours…` : 'Connexion en cours…';
    } else {
      $('#run-step').textContent = '';
    }
  }

  const stopRun = () => api('POST', '/automation/stop').catch((e) => toast(e.message, 'error'));
  $('#btn-stop').addEventListener('click', stopRun);
  $('#btn-stop-center').addEventListener('click', stopRun);
  $('#btn-clear').addEventListener('click', () => ($('#log').innerHTML = ''));

  // ---------- Liste et détails ----------
  async function loadAccounts() {
    accounts = await api('GET', '/accounts');
    if (!accounts.find((a) => a.id === selectedId)) selectedId = accounts[0] ? accounts[0].id : null;
    renderList();
    renderDetail();
  }

  // Statut réel : confirmé par l'API VRChat (voir src/presence.js), pas seulement par ce que le script a vu à l'écran.
  function statusOf(a) {
    if (run.busy && run.accountId === a.id) return { cls: 'run', text: 'Connexion en cours…' };
    const p = a.presence || { state: 'never' };
    switch (p.state) {
      case 'connected':
        return { cls: 'ok', text: 'Connecté dans le jeu (confirmé par l\'API)' };
      case 'screen':
        return { cls: 'warn', text: 'Connecté à l\'écran, API non confirmée' };
      case 'connecting':
        return { cls: 'run', text: 'Connexion en cours…' };
      case 'disconnected':
        return { cls: 'off', text: 'Déconnecté' };
      default:
        return { cls: '', text: 'Pas encore connecté' };
    }
  }

  function renderList() {
    const ul = $('#account-list');
    if (!accounts.length) {
      ul.innerHTML = '<li class="empty">Aucun compte pour le moment.</li>';
      return;
    }
    ul.innerHTML = accounts
      .map((a) => {
        const s = statusOf(a);
        return `<li><button data-id="${esc(a.id)}" ${a.id === selectedId ? 'aria-current="true"' : ''}>
          <span class="nick">${esc(a.nickname)}</span>
          <span class="stat"><i class="dot ${s.cls}"></i>${esc(s.text)}</span></button></li>`;
      })
      .join('');
  }

  $('#account-list').addEventListener('click', (e) => {
    const b = e.target.closest('button[data-id]');
    if (!b) return;
    selectedId = b.dataset.id;
    stopTotp();
    clearReveals();
    renderList();
    renderDetail();
  });

  function secretRow(a, field, label, present) {
    if (!present) return `<dt>${label}</dt><dd class="muted">Non renseigné</dd>`;
    const r = revealed.get(`${a.id}:${field}`);
    return `<dt>${label}</dt><dd><span class="secret">${r ? esc(r.value) : '••••••••••'}</span>
      <button class="btn small" data-act="${r ? 'hide' : 'reveal'}" data-field="${field}">${r ? 'Masquer' : 'Afficher'}</button></dd>`;
  }

  function ago(ts) {
    const m = Math.round((Date.now() - ts) / 60000);
    if (m < 1) return 'moins d\'une minute';
    if (m < 60) return `${m} min`;
    const h = Math.floor(m / 60);
    return h < 48 ? `${h} h` : `${Math.floor(h / 24)} j`;
  }

  /** État de la double authentification (méthode vue par VRChat + présence de la clé OTP ici). */
  function twoFactorText(a) {
    const tf = a.twoFactor;
    if (!tf) return a.hasTotp ? 'Clé OTP enregistrée <span class="muted">(méthode VRChat non vérifiée)</span>' : '<span class="muted">Non vérifiée</span>';
    if (tf.method === 'totp') return a.hasTotp ? 'TOTP actif ✓ <span class="muted">clé enregistrée : code automatique</span>' : '<strong class="warn-text">TOTP actif, mais aucune clé OTP enregistrée</strong>';
    if (tf.method === 'emailOtp') return 'Code par e-mail <span class="muted">(vous le saisirez à chaque connexion)</span>';
    if (tf.method === 'none') return 'Aucune';
    return 'Autre méthode <span class="muted">(non prise en charge)</span>';
  }

  function renderDetail() {
    const box = $('#detail');
    const a = accounts.find((x) => x.id === selectedId);
    if (!a) {
      box.innerHTML = '<p class="empty">Ajoutez un compte pour commencer.</p>';
      return;
    }
    const s = statusOf(a);
    const busy = run.busy;
    const g = a.lastGameLogin;
    box.innerHTML = `
      <div class="detail-head"><h2>${esc(a.nickname)}</h2><span class="stat muted"><i class="dot ${s.cls}"></i> ${esc(s.text)}</span></div>
      <dl class="fields">
        <dt>Identifiant</dt><dd>${esc(a.username)}</dd>
        ${secretRow(a, 'password', 'Mot de passe', a.hasPassword)}
        ${secretRow(a, 'totp', 'Clé OTP', a.hasTotp)}
        <dt>Double authentification</dt><dd>${twoFactorText(a)} <button class="btn small" data-act="check2fa">Vérifier</button></dd>
        <dt>Pseudo VRChat</dt><dd>${a.displayName ? esc(a.displayName) : '<span class="muted">Inconnu (visible après une connexion API)</span>'}</dd>
        <dt>Session API</dt><dd>${a.hasSession ? `Enregistrée (chiffrée)${a.sessionAt ? ` <span class="muted">il y a ${ago(a.sessionAt)}</span>` : ''}` : '<span class="muted">Aucune</span>'}</dd>
        <dt>Statut</dt><dd>${esc(s.text)}${a.presence && a.presence.detail ? ` <span class="muted">— ${esc(a.presence.detail)}</span>` : ''}
          <button class="btn small" data-act="api-refresh">Actualiser</button> <button class="btn small" data-act="api-connect">Connexion API</button></dd>
        ${g && !g.ok ? `<dt>Dernière erreur</dt><dd>${esc(g.message)}</dd>` : ''}
      </dl>
      ${a.hasTotp ? `<div class="totp-box">
          <div class="btn-row"><button class="btn small" data-act="totp">${totpState && totpState.id === a.id ? 'Masquer le code' : 'Afficher le code TOTP'}</button>
          <span class="muted" id="totp-left"></span></div>
          ${totpState && totpState.id === a.id ? '<div class="totp-code" id="totp-code"></div><div class="totp-bar"><i id="totp-bar"></i></div>' : ''}
        </div>` : ''}
      <div class="btn-row">
        <button class="btn primary" data-act="game-login" ${busy ? 'disabled' : ''}>Se connecter dans le jeu</button>
        <button class="btn" data-act="name">Changer le pseudo</button>
        <button class="btn" data-act="edit">Modifier</button>
        <button class="btn danger" data-act="delete">Supprimer</button>
      </div>`;
    if (totpState && totpState.id === a.id) paintTotp();
  }

  $('#detail').addEventListener('click', async (e) => {
    const b = e.target.closest('button[data-act]');
    if (!b) return;
    const a = accounts.find((x) => x.id === selectedId);
    if (!a) return;
    try {
      switch (b.dataset.act) {
        case 'reveal': {
          const field = b.dataset.field;
          const { value } = await api('POST', `/accounts/${a.id}/reveal`, { field });
          const key = `${a.id}:${field}`;
          clearTimeout((revealed.get(key) || {}).timer);
          revealed.set(key, { value, timer: setTimeout(() => { revealed.delete(key); renderDetail(); }, 20000) });
          renderDetail();
          break;
        }
        case 'hide':
          clearReveals(`${a.id}:${b.dataset.field}`);
          renderDetail();
          break;
        case 'totp':
          if (totpState && totpState.id === a.id) stopTotp();
          else await startTotp(a.id);
          renderDetail();
          break;
        case 'game-login':
          await api('POST', `/accounts/${a.id}/game-login`);
          break;
        case 'api-refresh':
        case 'api-connect': {
          b.disabled = true;
          try {
            const r = await api('POST', `/accounts/${a.id}/api-status`, { connect: b.dataset.act === 'api-connect' });
            if (r.api === 'needEmailCode') {
              openApiCodeDialog(a);
            } else if (r.api === 'nosession') {
              toast('Aucune session API enregistrée : utilisez « Connexion API ».', 'error');
            } else if (r.api === 'expired') {
              toast('Session API expirée : utilisez « Connexion API ».', 'error');
            } else {
              toast(`API VRChat : ${({ online: 'en ligne dans le jeu', active: 'actif (site/API), pas dans le jeu', offline: 'hors ligne' })[r.userState] || r.userState}.`, r.userState === 'online' ? 'ok' : 'info');
            }
            await loadAccounts();
          } finally {
            b.disabled = false;
          }
          break;
        }
        case 'check2fa':
          if (!confirm('Cette vérification interroge l\'API VRChat (une seule requête). Si le compte utilise le code par e-mail, VRChat enverra un e-mail. Continuer ?')) break;
          b.disabled = true;
          try {
            const r = await api('POST', `/accounts/${a.id}/check-2fa`);
            const msg = { totp: r.hasKey ? 'TOTP actif : la clé enregistrée sera utilisée automatiquement.' : 'TOTP actif, mais aucune clé OTP enregistrée : ajoutez-la avec « Modifier ».', emailOtp: 'Code par e-mail : une fenêtre vous demandera le code à chaque connexion.', none: 'Aucune double authentification.', other: 'Méthode non prise en charge.' }[r.method];
            toast(msg, r.method === 'totp' && !r.hasKey ? 'error' : 'ok');
            await loadAccounts();
          } finally {
            b.disabled = false;
          }
          break;
        case 'name':
          openNameDialog(a);
          break;
        case 'edit':
          openAccountDialog(a);
          break;
        case 'delete':
          if (confirm(`Supprimer définitivement « ${a.nickname} » (mot de passe, clé OTP et session comprises) ?`)) {
            await api('DELETE', `/accounts/${a.id}`);
            await loadAccounts();
          }
          break;
      }
    } catch (err) {
      toast(err.message, 'error');
    }
  });

  function clearReveals(onlyKey) {
    for (const [k, v] of revealed) {
      if (!onlyKey || k === onlyKey) {
        clearTimeout(v.timer);
        revealed.delete(k);
      }
    }
  }

  // ---------- Code TOTP ----------
  async function startTotp(id) {
    const r = await api('GET', `/accounts/${id}/totp`);
    totpState = { id, ...r, fetchedAt: Date.now() };
    clearInterval(totpTimer);
    totpTimer = setInterval(tickTotp, 250);
  }
  function stopTotp() {
    clearInterval(totpTimer);
    totpTimer = null;
    totpState = null;
  }
  async function tickTotp() {
    if (!totpState) return;
    const left = totpState.remaining - (Date.now() - totpState.fetchedAt) / 1000;
    if (left <= 0) {
      try {
        const r = await api('GET', `/accounts/${totpState.id}/totp`);
        totpState = { id: totpState.id, ...r, fetchedAt: Date.now() };
      } catch {
        stopTotp();
        renderDetail();
        return;
      }
    }
    paintTotp();
  }
  function paintTotp() {
    if (!totpState) return;
    const left = Math.max(0, totpState.remaining - (Date.now() - totpState.fetchedAt) / 1000);
    const code = $('#totp-code');
    if (code) code.textContent = totpState.code.replace(/^(\d{3})(\d+)$/, '$1 $2');
    const bar = $('#totp-bar');
    if (bar) {
      bar.style.width = `${(left / totpState.period) * 100}%`;
      bar.classList.toggle('low', left < 5);
    }
    const label = $('#totp-left');
    if (label) label.textContent = `Expire dans ${Math.ceil(left)} s`;
  }

  // Boutons « Annuler / Fermer » : ferment simplement leur boîte de dialogue, sans rien envoyer.
  document.addEventListener('click', (e) => {
    const b = e.target.closest('[data-close]');
    if (b) b.closest('dialog').close();
  });

  // ---------- Compte : ajout / modification ----------
  function openAccountDialog(account) {
    editingId = account ? account.id : null;
    const f = $('#form-account');
    f.reset();
    $('#account-title').textContent = account ? `Modifier « ${account.nickname} »` : 'Ajouter un compte';
    $('#edit-hint').hidden = !account;
    $('#row-clear-totp').hidden = !(account && account.hasTotp);
    $('#account-error').textContent = '';
    f.querySelectorAll('input[type=password]').forEach((i) => (i.type = 'password'));
    document.querySelectorAll('[data-toggle]').forEach((b) => (b.textContent = 'Afficher'));
    f.elements.password.required = !account;
    if (account) {
      f.elements.nickname.value = account.nickname;
      f.elements.username.value = account.username;
    }
    $('#dlg-account').showModal();
  }
  $('#btn-add').addEventListener('click', () => openAccountDialog(null));

  document.addEventListener('click', (e) => {
    const b = e.target.closest('[data-toggle]');
    if (!b) return;
    const input = document.getElementById(b.dataset.toggle);
    const show = input.type === 'password';
    input.type = show ? 'text' : 'password';
    b.textContent = show ? 'Masquer' : 'Afficher';
  });

  $('#form-account').addEventListener('submit', async (e) => {
    e.preventDefault();
    const f = e.target;
    const body = {
      nickname: f.elements.nickname.value,
      username: f.elements.username.value,
      password: f.elements.password.value,
      totpInput: f.elements.totpInput.value,
      clearTotp: f.elements.clearTotp.checked,
    };
    try {
      const saved = editingId ? await api('PUT', `/accounts/${editingId}`, body) : await api('POST', '/accounts', body);
      selectedId = saved.id;
      $('#dlg-account').close();
      await loadAccounts();
    } catch (err) {
      $('#account-error').textContent = err.message;
    }
  });

  // ---------- Connexion API : code reçu par e-mail ----------
  let apiCodeAccountId = null;
  function openApiCodeDialog(a) {
    apiCodeAccountId = a.id;
    $('#form-apicode').reset();
    $('#apicode-error').textContent = '';
    $('#dlg-apicode').showModal();
  }
  $('#form-apicode').addEventListener('submit', async (e) => {
    e.preventDefault();
    const btn = $('#apicode-save');
    btn.disabled = true;
    $('#apicode-error').textContent = '';
    try {
      await api('POST', `/accounts/${apiCodeAccountId}/api-email-code`, { code: e.target.elements.code.value });
      await api('POST', `/accounts/${apiCodeAccountId}/api-status`, { connect: false });
      $('#dlg-apicode').close();
      toast('Connecté à l\'API VRChat.', 'ok');
      await loadAccounts();
    } catch (err) {
      $('#apicode-error').textContent = err.message;
    } finally {
      btn.disabled = false;
    }
  });

  // ---------- Changer le pseudo ----------
  function openNameDialog(a) {
    nameAccountId = a.id;
    $('#form-name').reset();
    $('#name-current').textContent = a.displayName ? `Pseudo actuel : ${a.displayName}` : 'Pseudo actuel inconnu.';
    $('#name-code-row').hidden = true;
    $('#name-error').textContent = '';
    $('#dlg-name').showModal();
  }

  $('#form-name').addEventListener('submit', async (e) => {
    e.preventDefault();
    const f = e.target;
    const btn = $('#name-save');
    btn.disabled = true;
    $('#name-error').textContent = '';
    try {
      if (!$('#name-code-row').hidden && f.elements.emailCode.value.trim()) {
        await api('POST', `/accounts/${nameAccountId}/api-email-code`, { code: f.elements.emailCode.value });
      }
      const res = await api('POST', `/accounts/${nameAccountId}/display-name`, { displayName: f.elements.displayName.value });
      if (res.status === 'needEmailCode') {
        $('#name-code-row').hidden = false;
        f.elements.emailCode.focus();
        $('#name-error').textContent = 'VRChat a envoyé un code par e-mail : saisissez-le puis validez à nouveau.';
      } else {
        $('#dlg-name').close();
        toast(`Pseudo changé : ${res.displayName}`, 'ok');
        await loadAccounts();
      }
    } catch (err) {
      $('#name-error').textContent = err.message;
    } finally {
      btn.disabled = false;
    }
  });

  // ---------- Code e-mail pendant la connexion dans le jeu ----------
  $('#form-code').addEventListener('submit', async (e) => {
    e.preventDefault();
    try {
      await api('POST', '/automation/code', { code: e.target.elements.code.value });
      $('#dlg-code').close();
    } catch (err) {
      $('#code-error').textContent = err.message;
    }
  });
  $('#code-cancel').addEventListener('click', () => api('POST', '/automation/stop').catch(() => {}));
  $('#code-use-totp').addEventListener('click', async () => {
    try {
      await api('POST', '/automation/code', { useTotp: true });
      $('#dlg-code').close();
    } catch (err) {
      $('#code-error').textContent = err.message;
    }
  });
  $('#dlg-code').addEventListener('cancel', (e) => e.preventDefault()); // pas de fermeture par Échap (touche utilisée par le jeu)

  // ---------- Réglages ----------
  $('#btn-settings').addEventListener('click', async () => {
    try {
      const [s, screens] = await Promise.all([api('GET', '/settings'), api('GET', '/screens').catch(() => [])]);
      const sel = $('#s-screen');
      sel.innerHTML = '<option value="auto">Automatique (fenêtre VRChat)</option>' +
        screens.map((x) => `<option value="${x.index}">Écran ${x.index + 1}${x.primary ? ' (principal)' : ''} — ${x.w}×${x.h}</option>`).join('');
      const f = $('#form-settings');
      for (const el of f.elements) {
        if (!el.name || !(el.name in s)) continue;
        if (el.type === 'checkbox') el.checked = Boolean(s[el.name]);
        else el.value = s[el.name];
      }
      $('#settings-error').textContent = '';
      $('#dlg-settings').showModal();
    } catch (err) {
      toast(err.message, 'error');
    }
  });

  $('#form-settings').addEventListener('submit', async (e) => {
    e.preventDefault();
    const body = {};
    for (const el of e.target.elements) {
      if (!el.name) continue;
      body[el.name] = el.type === 'checkbox' ? el.checked : el.value;
    }
    try {
      await api('PUT', '/settings', body);
      $('#dlg-settings').close();
      toast('Réglages enregistrés.', 'ok');
    } catch (err) {
      $('#settings-error').textContent = err.message;
    }
  });

  // ---------- Calibration ----------
  const calibMode = () => run.busy && (run.kind === 'calibration' || run.kind === 'test');

  /** Pendant une calibration ou un test, la pop-up se réduit à la consigne en cours + bouton Arrêter. */
  function updateCalibMode() {
    const live = calibMode();
    $('#dlg-calib').classList.toggle('live', live);
    $('#calib-live').hidden = !live;
    if (!live) loadCalibration();
  }

  async function loadCalibration() {
    if (!$('#dlg-calib').open) return;
    const steps = await api('GET', '/calibration');
    $('#calib-list').innerHTML = steps
      .map((s) => {
        const thumb = s.hasTemplate
          ? `<img alt="" src="/api/calibration/${s.id}/image?token=${encodeURIComponent(token)}&t=${s.calibratedAt || 0}">`
          : 'Pas d\'image';
        const state = s.source === 'user'
          ? `Calibré le ${new Date(s.calibratedAt).toLocaleString('fr-FR', { dateStyle: 'short', timeStyle: 'short' })}`
          : s.source === 'default' ? 'Modèle intégré (1920×1080, en français) : calibrez si la reconnaissance échoue'
          : 'Coordonnées de secours uniquement';
        return `<li data-step="${s.id}">
          <div class="thumb">${thumb}</div>
          <div class="what"><strong>${esc(s.label)}</strong><span>${esc(s.hint)}</span><span>${esc(state)}</span></div>
          <div class="btn-row">
            <button class="btn small primary" data-cal="start" ${run.busy ? 'disabled' : ''}>Calibrer</button>
            <button class="btn small" data-cal="test" ${run.busy || !s.hasTemplate ? 'disabled' : ''}>Tester</button>
            <button class="btn small danger" data-cal="delete" ${s.source !== 'user' ? 'disabled' : ''}>Effacer</button>
          </div></li>`;
      })
      .join('');
  }

  $('#btn-calib').addEventListener('click', async () => {
    $('#dlg-calib').show(); // non modale : le reste de l'interface et le journal restent utilisables
    await loadCalibration();
  });
  $('#calib-close').addEventListener('click', () => $('#dlg-calib').close());
  $('#calib-stop').addEventListener('click', () => api('POST', '/automation/stop').catch((e) => toast(e.message, 'error')));
  $('#calib-list').addEventListener('click', async (e) => {
    const b = e.target.closest('button[data-cal]');
    if (!b) return;
    const step = b.closest('li').dataset.step;
    try {
      if (b.dataset.cal === 'delete') {
        await api('DELETE', `/calibration/${step}`);
        await loadCalibration();
      } else {
        await api('POST', `/calibration/${step}/${b.dataset.cal}`);
        run = { busy: true, kind: b.dataset.cal === 'start' ? 'calibration' : 'test' };
        $('#calib-live-text').textContent = 'Démarrage…';
        updateCalibMode();
      }
    } catch (err) {
      toast(err.message, 'error');
    }
  });
  // ---------- Session : compte à rebours et reprise après rechargement ----------
  function fmtLeft(sec) {
    const m = Math.max(0, Math.round(sec / 60));
    return m >= 60 ? `${Math.floor(m / 60)} h ${String(m % 60).padStart(2, '0')}` : `${m} min`;
  }

  async function checkState() {
    const res = await fetch('/api/state', { headers: token ? { 'X-Session-Token': token } : {} });
    return res.json();
  }

  function startIdlePoll() {
    clearInterval(idleTimer);
    const tick = async () => {
      try {
        const st = await checkState();
        if (!st.unlocked) {
          showLock(st.reason === 'idle' ? `Verrouillé après ${st.idleMinutes} min d'inactivité : saisissez à nouveau le mot de passe maître.` : 'Session terminée : saisissez à nouveau le mot de passe maître.');
          return;
        }
        $('#idle-left').textContent = st.idleRemainingSec === null ? '' : `Verrouillage auto dans ${fmtLeft(st.idleRemainingSec)}`;
      } catch {
        /* serveur momentanément injoignable : on réessaiera */
      }
    };
    tick();
    idleTimer = setInterval(tick, 30000);
  }

  async function boot() {
    // Ouverture depuis l'icône de la barre d'état : code à usage unique échangé contre un jeton de session.
    const launch = new URLSearchParams(location.search).get('launch');
    if (launch) {
      history.replaceState(null, '', location.pathname);
      try {
        const r = await fetch('/api/launch', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Requested-With': 'gestionnaire' }, body: JSON.stringify({ code: launch }) });
        if (r.ok) sessionStorage.setItem(TOKEN_KEY, (await r.json()).token);
      } catch {
        /* retour à l'écran de verrouillage */
      }
    }
    const saved = sessionStorage.getItem(TOKEN_KEY);
    if (saved) {
      token = saved;
      try {
        const st = await checkState();
        if (st.unlocked) {
          $('#lock').hidden = true;
          $('#app').hidden = false;
          openStream();
          startIdlePoll();
          await loadAccounts();
          return;
        }
        token = null;
        return showLock(st.reason === 'idle' ? `Verrouillé après ${st.idleMinutes} min d'inactivité : saisissez à nouveau le mot de passe maître.` : '');
      } catch {
        token = null;
      }
    }
    showLock();
  }

  // ---------- Démarrage ----------
  boot();
})();
