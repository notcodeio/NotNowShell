const HOST_NAME = "com.notnow.safe";
const PENDING_TTL_MS = 45000;

let port = null;
let queue = [];
let cachedTheme = null;

function ensurePort() {
  if (port) return port;
  port = chrome.runtime.connectNative(HOST_NAME);
  port.onMessage.addListener((msg) => {
    const item = queue.shift();
    if (item) item.resolve(msg);
  });
  port.onDisconnect.addListener(() => {
    const errMsg = chrome.runtime.lastError?.message || "Native host disconnected";
    port = null;
    while (queue.length) {
      const item = queue.shift();
      item.reject(new Error(errMsg));
    }
  });
  return port;
}

function sendHost(payload) {
  return new Promise((resolve, reject) => {
    try {
      const p = ensurePort();
      queue.push({ resolve, reject });
      p.postMessage(payload);
    } catch (e) {
      reject(e);
    }
  });
}

function hostOf(url) {
  try {
    return new URL(url).hostname.replace(/^www\./i, "").toLowerCase();
  } catch {
    return "";
  }
}

async function setBadgeForTab(tabId, count) {
  if (!tabId || tabId < 0) return;
  try {
    await chrome.action.setBadgeBackgroundColor({ tabId, color: cachedTheme?.accent || "#8caaee" });
    await chrome.action.setBadgeText({ tabId, text: count > 0 ? String(count) : "" });
  } catch {}
}

async function getMatchesForUrl(url) {
  const host = hostOf(url);
  if (!host) return { unlocked: false, passwordless: false, matches: [], theme: cachedTheme };
  const status = await sendHost({ op: "status" });
  if (status?.theme) cachedTheme = status.theme;
  if (!status?.ok || !status.unlocked) {
    return { unlocked: false, passwordless: !!status?.passwordless, matches: [], theme: cachedTheme };
  }
  const list = await sendHost({ op: "list", domain: url });
  if (!list?.ok) {
    return { unlocked: false, passwordless: !!status?.passwordless, matches: [], theme: cachedTheme };
  }
  const matches = (list.entries || []).filter((e) => e.siteMatch && !e.exactDup);
  return { unlocked: true, passwordless: !!status?.passwordless, matches, theme: cachedTheme };
}

function fillFormOnPage(username, password) {
  const isVisible = (el) => {
    if (!el || el.disabled || el.readOnly) return false;
    const style = window.getComputedStyle(el);
    if (style.display === "none" || style.visibility === "hidden" || style.opacity === "0") return false;
    const rect = el.getBoundingClientRect();
    return rect.width > 4 && rect.height > 4;
  };

  const setNativeValue = (el, val) => {
    const lastValue = el.value;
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
  };

  const allInputs = Array.from(document.querySelectorAll("input"));
  const passInputs = allInputs.filter((el) => el.type === "password" && isVisible(el));
  const userCandidates = allInputs.filter((el) => {
    const t = (el.type || "text").toLowerCase();
    return (t === "text" || t === "email" || t === "tel" || t === "search" || t === "") && isVisible(el);
  });

  let filled = false;
  if (password && passInputs.length > 0) {
    const passEl = passInputs[0];
    if (username) {
      const scope = passEl.form ? Array.from(passEl.form.querySelectorAll("input")).filter((x) => userCandidates.includes(x)) : userCandidates;
      let userEl = scope.find((x) => /user|login|mail|name|account|логин/i.test(`${x.name} ${x.id} ${x.autocomplete} ${x.placeholder}`)) || null;
      if (!userEl) {
        const idx = allInputs.indexOf(passEl);
        for (let i = idx - 1; i >= 0; --i) {
          if (userCandidates.includes(allInputs[i])) {
            userEl = allInputs[i];
            break;
          }
        }
      }
      if (!userEl && userCandidates.length > 0) userEl = userCandidates[0];
      if (userEl) {
        userEl.focus();
        setNativeValue(userEl, username);
        filled = true;
      }
    }
    passEl.focus();
    setNativeValue(passEl, password);
    filled = true;
  } else if (username && userCandidates.length > 0) {
    const active = document.activeElement && userCandidates.includes(document.activeElement)
      ? document.activeElement
      : (userCandidates.find((x) => /user|login|mail|name|account|логин/i.test(`${x.name} ${x.id} ${x.autocomplete} ${x.placeholder}`)) || userCandidates[0]);
    active.focus();
    setNativeValue(active, username);
    filled = true;
  }

  return filled;
}

chrome.tabs.onUpdated.addListener((tabId, changeInfo, tab) => {
  if (changeInfo.status === "complete" && tab?.url && /^https?:/i.test(tab.url)) {
    getMatchesForUrl(tab.url)
      .then((info) => setBadgeForTab(tabId, info.matches.length))
      .catch(() => {});
  }
});

chrome.tabs.onActivated.addListener(({ tabId }) => {
  chrome.tabs.get(tabId, (tab) => {
    if (chrome.runtime.lastError || !tab?.url || !/^https?:/i.test(tab.url)) {
      setBadgeForTab(tabId, 0);
      return;
    }
    getMatchesForUrl(tab.url)
      .then((info) => setBadgeForTab(tabId, info.matches.length))
      .catch(() => {});
  });
});

chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
  (async () => {
    if (msg.type === "host") {
      const reply = await sendHost(msg.payload);
      sendResponse(reply);
      return;
    }

    if (msg.type === "autofill") {
      const res = await sendHost({ op: "get", id: msg.id });
      if (!res || !res.ok || !res.entry) {
        sendResponse(res || { ok: false, error: "not_found" });
        return;
      }
      const tabs = await chrome.tabs.query({ active: true, currentWindow: true });
      const tab = tabs[0];
      if (!tab || !tab.id) {
        sendResponse({ ok: false, error: "no_tab" });
        return;
      }
      const results = await chrome.scripting.executeScript({
        target: { tabId: tab.id, allFrames: true },
        func: fillFormOnPage,
        args: [res.entry.user || "", res.entry.password || ""],
      });
      const anyFilled = results.some((r) => r && r.result === true);
      sendResponse({ ok: anyFilled, error: anyFilled ? "" : "no_fields" });
      return;
    }

    if (msg.type === "pageStatus") {
      const pageUrl = msg.url || sender.tab?.url || "";
      const info = await getMatchesForUrl(pageUrl);
      if (sender.tab?.id) {
        await setBadgeForTab(sender.tab.id, msg.hasForm ? info.matches.length : 0);
      }
      sendResponse({ ok: true, ...info });
      return;
    }

    if (msg.type === "fillById") {
      let res = await sendHost({ op: "get", id: msg.id });
      if (!res?.ok && res?.error === "locked") {
        await sendHost({ op: "status" });
        res = await sendHost({ op: "get", id: msg.id });
      }
      if (!res?.ok || !res.entry) {
        sendResponse({ ok: false, error: res?.error || "not_found" });
        return;
      }
      sendResponse({
        ok: true,
        user: res.entry.user || "",
        password: res.entry.password || "",
      });
      return;
    }

    if (msg.type === "stagePendingSave") {
      const host = hostOf(msg.url || sender.tab?.url || "");
      if (!host || !msg.password) {
        sendResponse({ ok: false });
        return;
      }
      await chrome.storage.session.set({
        pendingSave: {
          host,
          url: msg.url || sender.tab?.url || "",
          user: msg.user || "",
          password: msg.password,
          at: Date.now(),
        },
      });
      sendResponse({ ok: true });
      return;
    }

    if (msg.type === "checkPendingSave") {
      const data = await chrome.storage.session.get("pendingSave");
      const pending = data?.pendingSave;
      const currentHost = hostOf(msg.url || sender.tab?.url || "");
      if (!pending || Date.now() - pending.at > PENDING_TTL_MS || !currentHost || currentHost !== pending.host) {
        if (pending && Date.now() - pending.at > PENDING_TTL_MS) {
          await chrome.storage.session.remove("pendingSave");
        }
        sendResponse({ ok: true, pending: null });
        return;
      }
      const info = await getMatchesForUrl(pending.url || msg.url);
      if (!info.unlocked) {
        sendResponse({ ok: true, pending: null });
        return;
      }
      let existingId = 0;
      for (const item of info.matches) {
        const sameUser = (item.user || "").toLowerCase() === (pending.user || "").toLowerCase();
        if (sameUser) {
          const full = await sendHost({ op: "get", id: item.id });
          if (full?.ok && full.entry) {
            if (full.entry.password === pending.password) {
              // Exact credential is already saved.
              await chrome.storage.session.remove("pendingSave");
              sendResponse({ ok: true, pending: null });
              return;
            }
            existingId = item.id;
            break;
          }
        }
      }
      sendResponse({
        ok: true,
        pending: {
          ...pending,
          existingId,
        },
      });
      return;
    }

    if (msg.type === "commitPendingSave") {
      const data = await chrome.storage.session.get("pendingSave");
      const pending = data?.pendingSave;
      if (!pending || !pending.password) {
        sendResponse({ ok: false, error: "nothing_pending" });
        return;
      }
      const res = await sendHost({
        op: "save",
        id: msg.existingId || 0,
        title: pending.host,
        url: pending.url,
        user: pending.user,
        password: pending.password,
        note: "",
      });
      await chrome.storage.session.remove("pendingSave");
      if (res?.ok && sender.tab?.id && sender.tab?.url) {
        const info = await getMatchesForUrl(sender.tab.url);
        await setBadgeForTab(sender.tab.id, info.matches.length);
      }
      sendResponse(res || { ok: false });
      return;
    }

    if (msg.type === "dismissPendingSave") {
      await chrome.storage.session.remove("pendingSave");
      sendResponse({ ok: true });
      return;
    }

    if (msg.type === "generatePassword") {
      const res = await sendHost({
        op: "generate",
        length: msg.length || 20,
        symbols: msg.symbols !== false,
      });
      sendResponse(res || { ok: false });
      return;
    }

    if (msg.type === "openSafePopup") {
      try {
        if (chrome.action && typeof chrome.action.openPopup === "function") {
          await chrome.action.openPopup();
          sendResponse({ ok: true });
          return;
        }
      } catch {}
      await chrome.windows.create({
        url: chrome.runtime.getURL("popup.html"),
        type: "popup",
        width: 390,
        height: 560,
      });
      sendResponse({ ok: true });
      return;
    }

    sendResponse({ ok: false, error: "unknown_message" });
  })().catch((e) => {
    sendResponse({ ok: false, error: "host_error", message: String(e?.message || e) });
  });
  return true;
});
