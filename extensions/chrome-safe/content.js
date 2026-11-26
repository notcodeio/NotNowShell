(() => {
  if (window.__notnowSafeLoaded) return;
  window.__notnowSafeLoaded = true;

  let cachedMatches = [];
  let cachedUnlocked = false;
  let activePairs = []; // [{ userEl, passEl }]
  let activeField = null;
  let dropdownOpen = false;
  let selectedIndex = 0;
  let dropdownActions = [];
  let suppressFocusOpen = false;
  let quickPromptDismissed = false;
  let quickBannerVisible = false;
  let pendingSave = null;
  let scanTimer = null;
  let pendingCheckTimer = null;
  let overlayTimer = null;

  const hostEl = document.createElement("div");
  hostEl.style.cssText =
    "position:fixed;inset:0;width:0;height:0;overflow:visible;pointer-events:none;z-index:2147483647;";
  const shadow = hostEl.attachShadow({ mode: "closed" });

  const styleEl = document.createElement("style");
  styleEl.textContent = `
    :host, * {
      box-sizing: border-box;
      font-family: var(--nn-font, "Segoe UI", system-ui, -apple-system, sans-serif);
    }
    [hidden] {
      display: none !important;
    }
    .badge-btn {
      position: fixed;
      width: 22px;
      height: 22px;
      border-radius: var(--nn-radius-btn, 6px);
      border: 1px solid var(--nn-accent, #8caaee);
      background: var(--nn-bg, #181b24);
      color: var(--nn-accent, #8caaee);
      display: flex;
      align-items: center;
      justify-content: center;
      cursor: pointer;
      pointer-events: auto;
      padding: 0;
      box-shadow: 0 2px 8px rgba(0, 0, 0, 0.35);
      transition: transform 0.12s ease, background 0.12s ease;
    }
    .badge-btn:hover {
      background: var(--nn-hover, #232838);
      transform: scale(1.06);
    }
    .badge-btn svg {
      width: 13px;
      height: 13px;
      fill: currentColor;
    }
    .dropdown {
      position: fixed;
      min-width: 240px;
      max-width: 340px;
      background: var(--nn-bg, #181b24);
      color: var(--nn-fg, #c6d0f5);
      border: 1px solid var(--nn-border, rgba(198, 208, 245, 0.16));
      border-radius: var(--nn-radius-card, 10px);
      box-shadow: 0 10px 28px rgba(0, 0, 0, 0.48);
      padding: 6px;
      pointer-events: auto;
    }
    .dd-head {
      font-size: 11px;
      color: var(--nn-muted, #8b91ad);
      padding: 4px 8px 6px;
      display: flex;
      align-items: center;
      justify-content: space-between;
      border-bottom: 1px solid var(--nn-border, rgba(198, 208, 245, 0.08));
      margin-bottom: 4px;
    }
    .dd-dot {
      display: inline-block;
      width: 7px;
      height: 7px;
      border-radius: 50%;
      background: var(--nn-accent, #8caaee);
      margin-right: 6px;
    }
    .dd-item {
      width: 100%;
      text-align: left;
      background: transparent;
      border: none;
      color: var(--nn-fg, #c6d0f5);
      border-radius: var(--nn-radius-btn, 7px);
      padding: 7px 9px;
      cursor: pointer;
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 8px;
      font-size: 13px;
    }
    .dd-item:hover,
    .dd-item.active {
      background: var(--nn-hover, #282d3d);
      outline: 1px solid var(--nn-accent, #8caaee);
    }
    .dd-open-btn {
      border: none;
      background: transparent;
      color: var(--nn-accent, #8caaee);
      font-size: 11px;
      font-weight: 500;
      cursor: pointer;
      padding: 2px 5px;
      border-radius: var(--nn-radius-btn, 5px);
    }
    .dd-open-btn:hover {
      background: var(--nn-surface, #202431);
    }
    .dd-sep {
      height: 1px;
      background: var(--nn-border, rgba(198, 208, 245, 0.08));
      margin: 4px 2px;
    }
    .dd-main {
      min-width: 0;
      display: flex;
      flex-direction: column;
    }
    .dd-user {
      font-weight: 600;
      white-space: nowrap;
      overflow: hidden;
      text-overflow: ellipsis;
    }
    .dd-sub {
      font-size: 11px;
      color: var(--nn-muted, #8b91ad);
      white-space: nowrap;
      overflow: hidden;
      text-overflow: ellipsis;
    }
    .dd-pill {
      font-size: 11px;
      font-weight: 600;
      background: var(--nn-accent, #8caaee);
      color: var(--nn-accent-ink, #11141c);
      padding: 2px 7px;
      border-radius: var(--nn-radius-btn, 5px);
      flex-shrink: 0;
    }
    .banner {
      position: fixed;
      top: 14px;
      right: 16px;
      width: 320px;
      max-width: calc(100vw - 32px);
      background: var(--nn-bg, #181b24);
      color: var(--nn-fg, #c6d0f5);
      border: 1px solid var(--nn-accent, #8caaee);
      border-radius: var(--nn-radius-card, 11px);
      box-shadow: 0 12px 32px rgba(0, 0, 0, 0.5);
      padding: 11px 12px;
      pointer-events: auto;
      display: flex;
      flex-direction: column;
      gap: 8px;
    }
    .banner-top {
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 8px;
    }
    .banner-title {
      display: flex;
      align-items: center;
      font-size: 13px;
      font-weight: 600;
    }
    .banner-sub {
      font-size: 12px;
      color: var(--nn-muted, #8b91ad);
      word-break: break-word;
    }
    .banner-actions {
      display: flex;
      flex-wrap: wrap;
      gap: 6px;
      justify-content: flex-end;
    }
    .btn {
      border: 1px solid var(--nn-border, rgba(198, 208, 245, 0.16));
      background: var(--nn-surface, #202431);
      color: var(--nn-fg, #c6d0f5);
      border-radius: var(--nn-radius-btn, 7px);
      padding: 5px 11px;
      font-size: 12px;
      font-weight: 500;
      cursor: pointer;
    }
    .btn:hover {
      background: var(--nn-hover, #2a3042);
    }
    .btn.primary {
      background: var(--nn-accent, #8caaee);
      color: var(--nn-accent-ink, #11141c);
      border-color: transparent;
      font-weight: 600;
    }
    .btn.primary:hover {
      filter: brightness(1.06);
    }
    .close-x {
      background: transparent;
      border: none;
      color: var(--nn-muted, #8b91ad);
      cursor: pointer;
      font-size: 15px;
      line-height: 1;
      padding: 2px 4px;
    }
    .close-x:hover {
      color: var(--nn-fg, #c6d0f5);
    }
  `;

  const badgesLayer = document.createElement("div");
  const dropdownEl = document.createElement("div");
  dropdownEl.className = "dropdown";
  dropdownEl.hidden = true;

  const bannerEl = document.createElement("div");
  bannerEl.className = "banner";
  bannerEl.hidden = true;

  shadow.appendChild(styleEl);
  shadow.appendChild(badgesLayer);
  shadow.appendChild(dropdownEl);
  shadow.appendChild(bannerEl);

  function applyTheme(t) {
    if (!t || typeof t !== "object") return;
    const s = hostEl.style;
    if (t.bg) s.setProperty("--nn-bg", t.bg);
    if (t.surface) s.setProperty("--nn-surface", t.surface);
    if (t.surfaceHover) s.setProperty("--nn-hover", t.surfaceHover);
    if (t.fg) s.setProperty("--nn-fg", t.fg);
    if (t.muted) s.setProperty("--nn-muted", t.muted);
    if (t.accent) s.setProperty("--nn-accent", t.accent);
    if (t.accentInk) s.setProperty("--nn-accent-ink", t.accentInk);
    if (t.border) s.setProperty("--nn-border", t.border);
    if (typeof t.radiusCard === "number") s.setProperty("--nn-radius-card", `${Math.max(0, t.radiusCard)}px`);
    if (typeof t.radiusBtn === "number") s.setProperty("--nn-radius-btn", `${Math.max(0, t.radiusBtn)}px`);
    if (t.font) s.setProperty("--nn-font", `"${t.font}", "Segoe UI", system-ui, sans-serif`);
  }

  function ensureMounted() {
    if (!hostEl.isConnected && document.documentElement) {
      document.documentElement.appendChild(hostEl);
    }
  }

  function isVisible(el) {
    if (!el || !el.isConnected || el.disabled || el.readOnly) return false;
    const style = window.getComputedStyle(el);
    if (style.display === "none" || style.visibility === "hidden") return false;
    if (style.opacity === "0" && document.activeElement !== el) return false;
    const rect = el.getBoundingClientRect();
    return rect.width >= 36 && rect.height >= 16;
  }

  function isTextLikeInput(el) {
    const t = (el.type || "text").toLowerCase();
    return t === "text" || t === "email" || t === "tel" || t === "";
  }

  function looksLikeCaptcha(el) {
    const hint = `${el.name} ${el.id} ${el.placeholder} ${el.autocomplete}`.toLowerCase();
    return /captcha|капч|цифр|code|otp|sms|token/.test(hint);
  }

  function looksLikeLogin(el) {
    const hint = `${el.name} ${el.id} ${el.placeholder} ${el.autocomplete}`.toLowerCase();
    return /user|login|mail|name|account|nick|логин|почт|телефон/.test(hint) || el.type === "email" || el.autocomplete === "username";
  }

  function findPairs() {
    const allInputs = Array.from(document.querySelectorAll("input"));
    const passInputs = allInputs.filter((el) => el.type === "password" && isVisible(el));
    const pairs = [];
    const usedUsers = new Set();

    for (const passEl of passInputs) {
      const container = passEl.form || document;
      const scope = Array.from(container.querySelectorAll("input")).filter((el) => el !== passEl && isTextLikeInput(el) && isVisible(el) && !looksLikeCaptcha(el));
      let userEl = null;

      // Prefer explicit login-like input preceding passEl inside the same form.
      const passPos = allInputs.indexOf(passEl);
      const preceding = scope.filter((el) => {
        const idx = allInputs.indexOf(el);
        return idx >= 0 && idx < passPos;
      });
      userEl = preceding.slice().reverse().find((el) => looksLikeLogin(el))
        || preceding[preceding.length - 1]
        || scope.find((el) => looksLikeLogin(el))
        || null;

      if (userEl) usedUsers.add(userEl);
      pairs.push({ userEl, passEl });
    }

    // Standalone email/username step (e.g. Google/Microsoft 2-step sign-in).
    if (pairs.length === 0) {
      for (const el of allInputs) {
        if (!usedUsers.has(el) && isTextLikeInput(el) && isVisible(el) && !looksLikeCaptcha(el)) {
          if (el.autocomplete === "username" || el.type === "email" || /login|username|логин/i.test(`${el.name} ${el.id} ${el.placeholder}`)) {
            pairs.push({ userEl: el, passEl: null });
            break;
          }
        }
      }
    }
    return pairs;
  }

  function setNativeValue(el, val) {
    if (!el) return;
    const lastValue = el.value;
    try {
      el.dispatchEvent(new InputEvent("beforeinput", { bubbles: true, cancelable: true, inputType: "insertText", data: val }));
    } catch {}
    const proto = Object.getOwnPropertyDescriptor(window.HTMLInputElement.prototype, "value");
    if (proto && proto.set) proto.set.call(el, val);
    else el.value = val;
    if (el._valueTracker && typeof el._valueTracker.setValue === "function") {
      el._valueTracker.setValue(lastValue);
    }
    try {
      el.dispatchEvent(new InputEvent("input", { bubbles: true, cancelable: true, inputType: "insertText", data: val }));
    } catch {
      el.dispatchEvent(new Event("input", { bubbles: true }));
    }
    el.dispatchEvent(new Event("change", { bubbles: true }));
  }

  function pairForField(el) {
    const fresh = findPairs();
    if (fresh.length) activePairs = fresh;
    return activePairs.find((p) => p.userEl === el || p.passEl === el) || activePairs[0] || null;
  }

  async function applyEntry(id, targetEl) {
    try {
      const res = await chrome.runtime.sendMessage({ type: "fillById", id });
      if (!res?.ok) return;
      const pair = pairForField(targetEl || activeField);
      if (!pair) return;
      suppressFocusOpen = true;
      try {
        if (pair.userEl && res.user) {
          pair.userEl.focus();
          setNativeValue(pair.userEl, res.user);
        }
        if (pair.passEl && res.password) {
          pair.passEl.focus();
          setNativeValue(pair.passEl, res.password);
        }
      } finally {
        setTimeout(() => { suppressFocusOpen = false; }, 120);
      }
      dropdownOpen = false;
      dropdownEl.hidden = true;
      quickPromptDismissed = true;
      quickBannerVisible = false;
      renderBanner();
    } catch {}
  }

  function entryLabel(item, list) {
    const base = item.user || item.title || "(без логина)";
    const key = (item.user || "").toLowerCase();
    const sameUserCount = key ? list.filter((x) => (x.user || "").toLowerCase() === key).length : 0;
    if (sameUserCount <= 1) return base;
    const tag = item.host || item.title || `#${item.id}`;
    return `${base} — ${tag}`;
  }

  function isSignupPair(pair) {
    const passEl = pair?.passEl;
    if (!passEl) return false;
    if (passEl.autocomplete === "new-password") return true;
    const container = passEl.form || document;
    const visiblePassCount = Array.from(container.querySelectorAll('input[type="password"]')).filter((x) => isVisible(x)).length;
    if (visiblePassCount >= 2) return true;
    const hint = `${passEl.name} ${passEl.id} ${passEl.placeholder} ${pair?.userEl?.name || ""} ${pair?.userEl?.placeholder || ""} ${passEl.form?.action || ""}`.toLowerCase();
    return /register|signup|sign-up|create|new_pass|newpass|confirm|repeat|рег|созда|нов|повтор/.test(hint);
  }

  function hasSignupForm() {
    return activePairs.some((p) => isSignupPair(p));
  }

  function shouldOfferDropdown(field) {
    if (!cachedUnlocked || !field || !isVisible(field)) return false;
    const pair = pairForField(field);
    if (!pair) return false;
    return cachedMatches.length > 0 || field.type === "password" || isSignupPair(pair);
  }

  async function generatePasswordInto(targetEl) {
    try {
      const res = await chrome.runtime.sendMessage({ type: "generatePassword", length: 20, symbols: true });
      if (!res?.ok || !res.password) return;
      const pair = pairForField(targetEl || activeField);
      if (!pair) return;
      const container = pair.passEl?.form || document;
      const siblingPasses = pair.passEl
        ? Array.from(container.querySelectorAll('input[type="password"]')).filter((x) => isVisible(x))
        : [];
      const targets = siblingPasses.length ? siblingPasses : (pair.passEl ? [pair.passEl] : []);
      suppressFocusOpen = true;
      try {
        for (const pEl of targets) {
          pEl.focus();
          setNativeValue(pEl, res.password);
        }
      } finally {
        setTimeout(() => { suppressFocusOpen = false; }, 120);
      }
      dropdownOpen = false;
      dropdownEl.hidden = true;
      quickPromptDismissed = true;
      quickBannerVisible = false;

      const userVal = pair.userEl?.value?.trim() || "";
      await chrome.runtime.sendMessage({
        type: "stagePendingSave",
        url: location.href,
        user: userVal,
        password: res.password,
      });
      await checkPending();
    } catch {}
  }

  function updateDropdownSelection() {
    for (let i = 0; i < dropdownActions.length; ++i) {
      dropdownActions[i].el.classList.toggle("active", i === selectedIndex);
    }
    if (selectedIndex >= 0 && selectedIndex < dropdownActions.length) {
      dropdownActions[selectedIndex].el.scrollIntoView({ block: "nearest" });
    }
  }

  function renderDropdown() {
    dropdownActions = [];
    if (!dropdownOpen || !activeField || !shouldOfferDropdown(activeField)) {
      dropdownEl.hidden = true;
      return;
    }
    const r = activeField.getBoundingClientRect();
    const width = Math.min(Math.max(r.width, 260), 350);
    const left = Math.max(8, Math.min(r.left, window.innerWidth - width - 8));
    const top = Math.min(r.bottom + 4, window.innerHeight - 200);

    dropdownEl.style.left = `${left}px`;
    dropdownEl.style.top = `${top}px`;
    dropdownEl.style.width = `${width}px`;
    dropdownEl.textContent = "";

    const head = document.createElement("div");
    head.className = "dd-head";
    const leftLbl = document.createElement("span");
    const dot = document.createElement("span");
    dot.className = "dd-dot";
    leftLbl.appendChild(dot);
    leftLbl.appendChild(document.createTextNode("NotNow Сейф"));

    const openBtn = document.createElement("button");
    openBtn.type = "button";
    openBtn.className = "dd-open-btn";
    openBtn.textContent = "Открыть Сейф ↗";
    openBtn.onmousedown = (e) => {
      e.preventDefault();
      e.stopPropagation();
      chrome.runtime.sendMessage({ type: "openSafePopup" }).catch(() => {});
      dropdownOpen = false;
      renderDropdown();
    };

    head.appendChild(leftLbl);
    head.appendChild(openBtn);
    dropdownEl.appendChild(head);

    for (const item of cachedMatches) {
      const idx = dropdownActions.length;
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "dd-item";
      const main = document.createElement("div");
      main.className = "dd-main";
      const u = document.createElement("div");
      u.className = "dd-user";
      u.textContent = entryLabel(item, cachedMatches);
      const s = document.createElement("div");
      s.className = "dd-sub";
      s.textContent = item.title || item.host || item.url || "";
      main.appendChild(u);
      main.appendChild(s);

      const pill = document.createElement("span");
      pill.className = "dd-pill";
      pill.textContent = "ОК";

      btn.appendChild(main);
      btn.appendChild(pill);
      const run = () => applyEntry(item.id, activeField);
      btn.onmouseenter = () => {
        selectedIndex = idx;
        updateDropdownSelection();
      };
      btn.onmousedown = (e) => {
        e.preventDefault();
        run();
      };
      dropdownActions.push({ el: btn, run });
      dropdownEl.appendChild(btn);
    }

    const pair = pairForField(activeField);
    if (activeField.type === "password" || isSignupPair(pair)) {
      if (cachedMatches.length > 0) {
        const sep = document.createElement("div");
        sep.className = "dd-sep";
        dropdownEl.appendChild(sep);
      }
      const idx = dropdownActions.length;
      const genBtn = document.createElement("button");
      genBtn.type = "button";
      genBtn.className = "dd-item";
      const main = document.createElement("div");
      main.className = "dd-main";
      const t = document.createElement("div");
      t.className = "dd-user";
      t.textContent = "⚡ Сгенерировать пароль";
      const sub = document.createElement("div");
      sub.className = "dd-sub";
      sub.textContent = "20 символов, заполнит и сохранит";
      main.appendChild(t);
      main.appendChild(sub);
      const pill = document.createElement("span");
      pill.className = "dd-pill";
      pill.textContent = "Создать";
      genBtn.appendChild(main);
      genBtn.appendChild(pill);
      const run = () => generatePasswordInto(activeField);
      genBtn.onmouseenter = () => {
        selectedIndex = idx;
        updateDropdownSelection();
      };
      genBtn.onmousedown = (e) => {
        e.preventDefault();
        run();
      };
      dropdownActions.push({ el: genBtn, run });
      dropdownEl.appendChild(genBtn);
    }

    if (dropdownActions.length === 0) {
      dropdownEl.hidden = true;
      return;
    }
    selectedIndex = Math.max(0, Math.min(selectedIndex, dropdownActions.length - 1));
    updateDropdownSelection();
    dropdownEl.hidden = false;
  }

  function renderBadges() {
    ensureMounted();
    badgesLayer.textContent = "";
    if (!cachedUnlocked) return;
    const signup = hasSignupForm();
    if (cachedMatches.length === 0 && !signup) return;

    const seen = new Set();
    for (const pair of activePairs) {
      for (const field of [pair.userEl, pair.passEl]) {
        if (!field || seen.has(field) || !isVisible(field)) continue;
        if (cachedMatches.length === 0 && field.type !== "password") continue;
        seen.add(field);
        const r = field.getBoundingClientRect();
        if (r.bottom < 0 || r.top > window.innerHeight || r.right < 0 || r.left > window.innerWidth) continue;

        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "badge-btn";
        btn.title = cachedMatches.length > 0 ? "NotNow Сейф — вставить логин и пароль" : "NotNow Сейф — сгенерировать пароль";
        btn.style.left = `${Math.max(4, r.right - 28)}px`;
        btn.style.top = `${r.top + (r.height - 22) / 2}px`;
        btn.innerHTML = `<svg viewBox="0 0 24 24"><path d="M12.65 10A5.99 5.99 0 0 0 7 6c-3.31 0-6 2.69-6 6s2.69 6 6 6a5.99 5.99 0 0 0 5.65-4H17v4h4v-4h2v-4H12.65zM7 14c-1.1 0-2-.9-2-2s.9-2 2-2 2 .9 2 2-.9 2-2 2z"/></svg>`;
        btn.onmousedown = (e) => {
          e.preventDefault();
          e.stopPropagation();
          if (activeField === field && dropdownOpen) {
            dropdownOpen = false;
            renderDropdown();
          } else {
            activeField = field;
            selectedIndex = 0;
            dropdownOpen = true;
            renderDropdown();
          }
        };
        badgesLayer.appendChild(btn);
      }
    }
  }

  function renderBanner() {
    if (window !== window.top) {
      bannerEl.hidden = true;
      return;
    }
    ensureMounted();
    bannerEl.textContent = "";

    // Priority 1: Save/update prompt after login submit
    if (pendingSave) {
      const top = document.createElement("div");
      top.className = "banner-top";
      const title = document.createElement("div");
      title.className = "banner-title";
      const dot = document.createElement("span");
      dot.className = "dd-dot";
      title.appendChild(dot);
      title.appendChild(document.createTextNode(pendingSave.existingId ? "Обновить пароль?" : "Сохранить в NotNow Сейф?"));

      const close = document.createElement("button");
      close.type = "button";
      close.className = "close-x";
      close.textContent = "×";
      close.onclick = async () => {
        pendingSave = null;
        await chrome.runtime.sendMessage({ type: "dismissPendingSave" });
        renderBanner();
      };
      top.appendChild(title);
      top.appendChild(close);

      const sub = document.createElement("div");
      sub.className = "banner-sub";
      sub.textContent = [pendingSave.user || "(без логина)", pendingSave.host].filter(Boolean).join(" · ");

      const acts = document.createElement("div");
      acts.className = "banner-actions";
      const noBtn = document.createElement("button");
      noBtn.type = "button";
      noBtn.className = "btn";
      noBtn.textContent = "Не сейчас";
      noBtn.onclick = close.onclick;

      const saveBtn = document.createElement("button");
      saveBtn.type = "button";
      saveBtn.className = "btn primary";
      saveBtn.textContent = pendingSave.existingId ? "Обновить" : "Сохранить";
      saveBtn.onclick = async () => {
        const res = await chrome.runtime.sendMessage({
          type: "commitPendingSave",
          existingId: pendingSave.existingId || 0,
        });
        pendingSave = null;
        renderBanner();
        if (res?.ok) scheduleScan(50);
      };

      acts.appendChild(noBtn);
      acts.appendChild(saveBtn);
      bannerEl.appendChild(top);
      bannerEl.appendChild(sub);
      bannerEl.appendChild(acts);
      bannerEl.hidden = false;
      return;
    }

    // Priority 2: 1-click quick autofill or signup generator pill
    const showSignupBanner = hasSignupForm() && cachedMatches.length === 0;
    if (!quickPromptDismissed && quickBannerVisible && cachedUnlocked && activePairs.length > 0 && (cachedMatches.length > 0 || showSignupBanner)) {
      const top = document.createElement("div");
      top.className = "banner-top";
      const title = document.createElement("div");
      title.className = "banner-title";
      const dot = document.createElement("span");
      dot.className = "dd-dot";
      title.appendChild(dot);
      title.appendChild(document.createTextNode("NotNow Сейф"));

      const close = document.createElement("button");
      close.type = "button";
      close.className = "close-x";
      close.textContent = "×";
      close.onclick = () => {
        quickPromptDismissed = true;
        quickBannerVisible = false;
        renderBanner();
      };
      top.appendChild(title);
      top.appendChild(close);

      const sub = document.createElement("div");
      sub.className = "banner-sub";
      if (showSignupBanner) {
        sub.textContent = "Форма создания пароля — сгенерировать надёжный пароль?";
      } else if (cachedMatches.length === 1) {
        const m = cachedMatches[0];
        sub.textContent = `Вставить данные для входа: ${entryLabel(m, cachedMatches)}`;
      } else {
        sub.textContent = `Найдено аккаунтов для сайта: ${cachedMatches.length}`;
      }

      const acts = document.createElement("div");
      acts.className = "banner-actions";
      if (showSignupBanner) {
        const genBtn = document.createElement("button");
        genBtn.type = "button";
        genBtn.className = "btn primary";
        genBtn.textContent = "⚡ Сгенерировать";
        genBtn.onclick = () => generatePasswordInto(activePairs[0]?.passEl || activePairs[0]?.userEl);
        acts.appendChild(genBtn);
      } else if (cachedMatches.length === 1) {
        const okBtn = document.createElement("button");
        okBtn.type = "button";
        okBtn.className = "btn primary";
        okBtn.textContent = "ОК (вставить)";
        okBtn.onclick = () => applyEntry(cachedMatches[0].id, activePairs[0]?.passEl || activePairs[0]?.userEl);
        acts.appendChild(okBtn);
      } else {
        for (const m of cachedMatches.slice(0, 3)) {
          const accBtn = document.createElement("button");
          accBtn.type = "button";
          accBtn.className = "btn primary";
          accBtn.textContent = entryLabel(m, cachedMatches);
          accBtn.onclick = () => applyEntry(m.id, activePairs[0]?.passEl || activePairs[0]?.userEl);
          acts.appendChild(accBtn);
        }
      }

      bannerEl.appendChild(top);
      bannerEl.appendChild(sub);
      bannerEl.appendChild(acts);
      bannerEl.hidden = false;
      return;
    }

    bannerEl.hidden = true;
  }

  function updateOverlays() {
    renderBadges();
    renderDropdown();
  }

  function scheduleOverlays() {
    if (overlayTimer) return;
    overlayTimer = requestAnimationFrame(() => {
      overlayTimer = null;
      updateOverlays();
    });
  }

  function attachFieldListeners(pairs) {
    for (const pair of pairs) {
      for (const field of [pair.userEl, pair.passEl]) {
        if (!field || field.__notnowBound) continue;
        field.__notnowBound = true;
        field.addEventListener("focus", () => {
          activeField = field;
          if (!suppressFocusOpen && shouldOfferDropdown(field)) {
            selectedIndex = 0;
            dropdownOpen = true;
            renderDropdown();
          }
        });
        field.addEventListener("click", () => {
          activeField = field;
          if (shouldOfferDropdown(field)) {
            selectedIndex = 0;
            dropdownOpen = true;
            renderDropdown();
          }
        });
      }
    }
  }

  async function scanPage() {
    activePairs = findPairs();
    attachFieldListeners(activePairs);
    const hasForm = activePairs.length > 0;
    try {
      const res = await chrome.runtime.sendMessage({
        type: "pageStatus",
        url: location.href,
        hasForm,
      });
      if (res?.ok) {
        if (res.theme) applyTheme(res.theme);
        cachedUnlocked = !!res.unlocked;
        cachedMatches = res.matches || [];
        quickBannerVisible = hasForm && cachedUnlocked && !quickPromptDismissed && (cachedMatches.length > 0 || hasSignupForm());
      }
    } catch {}
    updateOverlays();
    renderBanner();
  }

  function scheduleScan(delay = 220) {
    clearTimeout(scanTimer);
    scanTimer = setTimeout(scanPage, delay);
  }

  async function checkPending() {
    if (window !== window.top) return;
    try {
      const res = await chrome.runtime.sendMessage({
        type: "checkPendingSave",
        url: location.href,
      });
      if (res?.ok) {
        pendingSave = res.pending || null;
        renderBanner();
      }
    } catch {}
  }

  function captureSubmittedPair(formHint) {
    const pairs = activePairs.length ? activePairs : findPairs();
    let target = pairs.find((p) => p.passEl && p.passEl.form === formHint && p.passEl.value)
      || pairs.find((p) => p.passEl && p.passEl.value);
    if (!target) {
      // Fallback: check any non-empty password input directly.
      const passEl = Array.from(document.querySelectorAll('input[type="password"]')).find((x) => x.value);
      if (passEl) target = { userEl: null, passEl };
    }
    if (!target || !target.passEl?.value) return;

    const password = target.passEl.value;
    const user = target.userEl?.value?.trim() || "";
    chrome.runtime.sendMessage({
      type: "stagePendingSave",
      url: location.href,
      user,
      password,
    }).catch(() => {});

    // Handle SPA logins that do not trigger full page navigation.
    clearTimeout(pendingCheckTimer);
    pendingCheckTimer = setTimeout(checkPending, 1100);
  }

  document.addEventListener("submit", (e) => captureSubmittedPair(e.target), true);
  document.addEventListener("click", (e) => {
    const btn = e.target?.closest?.('button, input[type="submit"], input[type="button"]');
    if (btn && activePairs.some((p) => p.passEl && p.passEl.value && (!p.passEl.form || p.passEl.form === btn.form))) {
      captureSubmittedPair(btn.form || null);
    }
  }, true);
  document.addEventListener("keydown", (e) => {
    const isManagedField = activePairs.some((p) => p.userEl === e.target || p.passEl === e.target);
    if (dropdownOpen && dropdownActions.length > 0) {
      if (e.key === "ArrowDown") {
        e.preventDefault();
        e.stopPropagation();
        selectedIndex = (selectedIndex + 1) % dropdownActions.length;
        updateDropdownSelection();
        return;
      }
      if (e.key === "ArrowUp") {
        e.preventDefault();
        e.stopPropagation();
        selectedIndex = (selectedIndex - 1 + dropdownActions.length) % dropdownActions.length;
        updateDropdownSelection();
        return;
      }
      if (e.key === "Enter" && selectedIndex >= 0 && selectedIndex < dropdownActions.length) {
        e.preventDefault();
        e.stopPropagation();
        dropdownActions[selectedIndex].run();
        return;
      }
    } else if (isManagedField && e.key === "ArrowDown" && shouldOfferDropdown(e.target)) {
      e.preventDefault();
      activeField = e.target;
      selectedIndex = 0;
      dropdownOpen = true;
      renderDropdown();
      return;
    }

    if (e.key === "Escape" && dropdownOpen) {
      dropdownOpen = false;
      renderDropdown();
    } else if (e.key === "Enter" && activePairs.some((p) => (p.userEl === e.target || p.passEl === e.target) && p.passEl?.value)) {
      captureSubmittedPair(e.target?.form || null);
    }
  }, true);

  document.addEventListener("mousedown", (e) => {
    if (!dropdownOpen) return;
    if (e.target === hostEl) return;
    if (activePairs.some((p) => p.userEl === e.target || p.passEl === e.target)) return;
    dropdownOpen = false;
    renderDropdown();
  }, true);

  document.addEventListener("focusin", (e) => {
    const el = e.target;
    if (!el || el.tagName !== "INPUT") return;
    if (!activePairs.some((p) => p.userEl === el || p.passEl === el)) {
      activeField = el;
      scanPage().then(() => {
        if (!suppressFocusOpen && shouldOfferDropdown(el) &&
            activePairs.some((p) => p.userEl === el || p.passEl === el)) {
          selectedIndex = 0;
          dropdownOpen = true;
          renderDropdown();
        }
      });
    }
  }, true);

  window.addEventListener("scroll", scheduleOverlays, true);
  window.addEventListener("resize", scheduleOverlays, true);

  const observer = new MutationObserver(() => scheduleScan(80));
  if (document.documentElement) {
    observer.observe(document.documentElement, {
      childList: true,
      subtree: true,
      attributes: true,
      attributeFilter: ["style", "class", "hidden", "aria-hidden", "disabled", "type"],
    });
  }

  scheduleScan(80);
  setTimeout(checkPending, 350);
})();
