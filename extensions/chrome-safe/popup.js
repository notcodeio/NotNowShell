const el = (id) => document.getElementById(id);

let currentTabUrl = "";
let currentTabTitle = "";
let vaultExists = true;
let resetArmed = false;

function applyTheme(t) {
  if (!t || typeof t !== "object") return;
  const r = document.documentElement.style;
  if (t.bg) r.setProperty("--bg", t.bg);
  if (t.chrome) r.setProperty("--chrome", t.chrome);
  if (t.surface) r.setProperty("--surface", t.surface);
  if (t.surfaceHover) r.setProperty("--surface-hover", t.surfaceHover);
  if (t.fg) r.setProperty("--fg", t.fg);
  if (t.muted) r.setProperty("--muted", t.muted);
  if (t.accent) r.setProperty("--accent", t.accent);
  if (t.accentInk) r.setProperty("--accent-ink", t.accentInk);
  if (t.danger) r.setProperty("--danger", t.danger);
  if (t.border) r.setProperty("--border", t.border);
  if (typeof t.radiusCard === "number") r.setProperty("--radius-card", `${Math.max(0, t.radiusCard)}px`);
  if (typeof t.radiusBtn === "number") r.setProperty("--radius-btn", `${Math.max(0, t.radiusBtn)}px`);
  if (t.font) r.setProperty("--font-family", `"${t.font}", "Segoe UI", system-ui, sans-serif`);
}

if (chrome.storage?.local) {
  chrome.storage.local.get("safeTheme").then((d) => {
    if (d?.safeTheme) applyTheme(d.safeTheme);
  }).catch(() => {});
}

function hostCall(payload) {
  return chrome.runtime.sendMessage({ type: "host", payload });
}

function showView(name) {
  for (const id of ["errorView", "unlockView", "listView", "editView"]) {
    el(id).hidden = id !== name;
  }
  el("topActions").hidden = name !== "listView" && name !== "editView";
}

function showStatus(targetId, text, bad = false) {
  const node = el(targetId);
  if (!text) {
    node.hidden = true;
    node.textContent = "";
    return;
  }
  node.textContent = text;
  node.className = bad ? "status bad" : "status";
  node.hidden = false;
}

async function loadTabInfo() {
  try {
    const tabs = await chrome.tabs.query({ active: true, currentWindow: true });
    if (tabs[0]) {
      currentTabUrl = tabs[0].url || "";
      currentTabTitle = tabs[0].title || "";
    }
  } catch {
    currentTabUrl = "";
    currentTabTitle = "";
  }
}

async function refreshStatus() {
  await loadTabInfo();
  const res = await hostCall({ op: "status" });
  if (!res || res.error === "host_error") {
    el("hostErrorText").textContent = res?.message || "Не удалось подключиться к com.notnow.safe.";
    showView("errorView");
    return;
  }
  if (res.theme) {
    applyTheme(res.theme);
    chrome.storage?.local?.set({ safeTheme: res.theme }).catch(() => {});
  }
  vaultExists = !!res.exists;
  resetArmed = false;
  el("resetVaultBtn").textContent = "Сбросить и создать новый сейф (.bak)";
  el("vaultPathText").textContent = res.path || "";
  el("lockBtn").hidden = !!res.passwordless;
  if (res.unlocked) {
    el("resetVaultBtn").hidden = true;
    showView("listView");
    await loadEntries();
    el("searchInput").focus();
  } else {
    el("unlockTitle").textContent = res.damaged ? "Сейф не открывается" : (vaultExists ? "Сейф закрыт" : "Создать сейф");
    el("repeatWrap").hidden = vaultExists;
    el("masterRepeat").required = !vaultExists;
    el("unlockSubmit").textContent = vaultExists ? "Открыть сейф" : "Создать сейф";
    if (res.damaged) {
      showStatus("unlockStatus", "Файл сейфа повреждён или создан другим пользователем Windows. Можно сбросить — старый файл сохранится рядом как .bak.", true);
      el("resetVaultBtn").hidden = false;
    } else {
      showStatus("unlockStatus", "");
      el("resetVaultBtn").hidden = true;
    }
    el("masterInput").value = "";
    el("masterRepeat").value = "";
    showView("unlockView");
    el("masterInput").focus();
  }
}

async function loadEntries() {
  const query = el("searchInput").value.trim();
  const res = await hostCall({ op: "list", query, domain: currentTabUrl });
  if (!res || !res.ok) {
    if (res?.error === "locked") return refreshStatus();
    showStatus("listStatus", res?.message || "Ошибка чтения списка", true);
    return;
  }
  const dupCount = Number(res.dupCount || 0);
  const dedupeBtn = el("dedupeBtn");
  dedupeBtn.hidden = dupCount <= 0;
  if (dupCount > 0) dedupeBtn.textContent = `Дубли (${dupCount})`;
  renderEntries(res.entries || []);
}

function renderEntries(entries) {
  const container = el("entriesContainer");
  container.textContent = "";
  if (!entries.length) {
    const empty = document.createElement("p");
    empty.className = "muted";
    empty.textContent = el("searchInput").value.trim() ? "Ничего не найдено." : "В сейфе пока нет записей.";
    container.appendChild(empty);
    return;
  }

  let shownSiteHeader = false;
  let shownOtherHeader = false;
  for (const item of entries) {
    if (item.siteMatch && !shownSiteHeader) {
      shownSiteHeader = true;
      const h = document.createElement("div");
      h.className = "section-label";
      h.textContent = "Для этого сайта";
      container.appendChild(h);
    } else if (!item.siteMatch && shownSiteHeader && !shownOtherHeader) {
      shownOtherHeader = true;
      const h = document.createElement("div");
      h.className = "section-label";
      h.textContent = "Остальные";
      container.appendChild(h);
    }

    const card = document.createElement("div");
    card.className = "entry" + (item.siteMatch ? " matched" : "");

    const head = document.createElement("div");
    head.className = "entry-head";
    const title = document.createElement("div");
    title.className = "entry-title";
    title.textContent = item.title || item.url || item.user || "(без названия)";
    head.appendChild(title);
    card.appendChild(head);

    const sub = document.createElement("div");
    sub.className = "entry-sub";
    sub.textContent = [item.user, item.url].filter(Boolean).join(" · ") || "Нет логина";
    card.appendChild(sub);

    const actions = document.createElement("div");
    actions.className = "entry-actions";

    const fillBtn = document.createElement("button");
    fillBtn.className = "btn small primary";
    fillBtn.textContent = "Вставить";
    fillBtn.onclick = async () => {
      const r = await chrome.runtime.sendMessage({ type: "autofill", id: item.id });
      if (r && r.ok) window.close();
      else showStatus("listStatus", r?.error === "no_fields" ? "На странице не найдены видимые поля логина/пароля" : (r?.message || "Не удалось вставить на страницу"), true);
    };
    actions.appendChild(fillBtn);

    if (item.user) {
      const userBtn = document.createElement("button");
      userBtn.className = "btn small";
      userBtn.textContent = "Логин";
      userBtn.onclick = async () => {
        await navigator.clipboard.writeText(item.user);
        showStatus("listStatus", "Логин скопирован.");
      };
      actions.appendChild(userBtn);
    }

    if (item.hasPassword) {
      const passBtn = document.createElement("button");
      passBtn.className = "btn small";
      passBtn.textContent = "Пароль";
      passBtn.onclick = async () => {
        const g = await hostCall({ op: "get", id: item.id });
        if (!g?.ok || !g.entry) return showStatus("listStatus", g?.message || "Не удалось получить пароль", true);
        await navigator.clipboard.writeText(g.entry.password || "");
        showStatus("listStatus", "Пароль скопирован в буфер.");
      };
      actions.appendChild(passBtn);
    }

    const editBtn = document.createElement("button");
    editBtn.className = "btn small";
    editBtn.textContent = "Изм.";
    editBtn.onclick = () => openEditor(item.id);
    actions.appendChild(editBtn);

    card.appendChild(actions);
    container.appendChild(card);
  }
}

async function openEditor(id = 0) {
  showStatus("editStatus", "");
  el("fPass").type = "password";
  if (id) {
    const res = await hostCall({ op: "get", id });
    if (!res?.ok || !res.entry) return;
    const e = res.entry;
    el("editTitle").textContent = "Изменить запись";
    el("editId").value = String(e.id);
    el("fTitle").value = e.title || "";
    el("fUrl").value = e.url || "";
    el("fUser").value = e.user || "";
    el("fPass").value = e.password || "";
    el("fPass").placeholder = "";
    el("fNote").value = e.note || "";
    el("deleteEntryBtn").hidden = false;
  } else {
    el("editTitle").textContent = "Новая запись";
    el("editId").value = "";
    let defaultHost = "";
    try { defaultHost = new URL(currentTabUrl).hostname.replace(/^www\./, ""); } catch {}
    el("fTitle").value = defaultHost || currentTabTitle || "";
    el("fUrl").value = currentTabUrl.startsWith("http") ? currentTabUrl : "";
    el("fUser").value = "";
    el("fPass").value = "";
    el("fPass").placeholder = "Введите или сгенерируйте пароль";
    el("fNote").value = "";
    el("deleteEntryBtn").hidden = true;
  }
  showView("editView");
  el("fUser").focus();
}

el("unlockForm").onsubmit = async (e) => {
  e.preventDefault();
  showStatus("unlockStatus", "");
  const password = el("masterInput").value;
  if (!vaultExists) {
    if (password.length < 8) return showStatus("unlockStatus", "Мастер-пароль должен быть не короче 8 символов.", true);
    if (password !== el("masterRepeat").value) return showStatus("unlockStatus", "Пароли не совпадают.", true);
    const res = await hostCall({ op: "create", password });
    if (!res?.ok) return showStatus("unlockStatus", res?.message || "Не удалось создать сейф.", true);
    return refreshStatus();
  }
  const res = await hostCall({ op: "unlock", password });
  if (!res?.ok) {
    const damaged = res?.error === "damaged";
    const msg = res?.error === "wrong_password" ? "Неверный мастер-пароль."
      : damaged ? "Файл сейфа повреждён или создан другим пользователем Windows. Нажмите ниже, чтобы сбросить (старый сохранится в .bak)."
      : (res?.message || "Не удалось открыть сейф.");
    el("resetVaultBtn").hidden = !damaged;
    return showStatus("unlockStatus", msg, true);
  }
  await refreshStatus();
};

el("resetVaultBtn").onclick = async () => {
  if (!resetArmed) {
    resetArmed = true;
    el("resetVaultBtn").textContent = "Точно сбросить? Старый уйдёт в .bak";
    return;
  }
  const res = await hostCall({ op: "reset" });
  if (!res?.ok) return showStatus("unlockStatus", res?.message || "Не удалось сбросить сейф.", true);
  await refreshStatus();
};

el("searchInput").oninput = () => loadEntries();
el("lockBtn").onclick = async () => {
  await hostCall({ op: "lock" });
  await refreshStatus();
};
el("addBtn").onclick = () => openEditor(0);
el("importCsvBtn").onclick = () => el("csvFileInput").click();
el("csvFileInput").onchange = async (e) => {
  const file = e.target.files?.[0];
  e.target.value = "";
  if (!file) return;
  try {
    let text = await file.text();
    if (text.charCodeAt(0) === 0xFEFF) text = text.slice(1);
    const res = await hostCall({ op: "importCsv", csv: text });
    if (!res?.ok) return showStatus("listStatus", res?.message || "Не удалось импортировать CSV.", true);
    await loadEntries();
    showStatus("listStatus", `Импорт: +${res.added}, дубли: ${res.duplicates || 0}, пропущено: ${res.skipped || 0}`);
  } catch (err) {
    showStatus("listStatus", String(err?.message || "Ошибка чтения CSV."), true);
  }
};
el("dedupeBtn").onclick = async () => {
  const res = await hostCall({ op: "dedupe" });
  if (!res?.ok) return showStatus("listStatus", res?.message || "Не удалось очистить дубли.", true);
  await loadEntries();
  showStatus("listStatus", `Удалено дублей: ${res.removed || 0}. Осталось записей: ${res.remaining ?? ""}`);
};
el("retryBtn").onclick = () => refreshStatus();
el("cancelEditBtn").onclick = () => { showView("listView"); loadEntries(); };

el("toggleEye").onclick = () => {
  el("fPass").type = el("fPass").type === "password" ? "text" : "password";
};

el("genPassBtn").onclick = async () => {
  const res = await hostCall({ op: "generate", length: 20, symbols: true });
  if (res?.ok && res.password) {
    el("fPass").value = res.password;
    el("fPass").type = "text";
  }
};

el("editForm").onsubmit = async (e) => {
  e.preventDefault();
  const payload = {
    op: "save",
    id: Number(el("editId").value || 0),
    title: el("fTitle").value.trim(),
    url: el("fUrl").value.trim(),
    user: el("fUser").value.trim(),
    password: el("fPass").value,
    note: el("fNote").value.trim(),
  };
  const res = await hostCall(payload);
  if (!res?.ok) return showStatus("editStatus", res?.message || "Не удалось сохранить.", true);
  showView("listView");
  await loadEntries();
  showStatus("listStatus", "Запись сохранена.");
};

el("deleteEntryBtn").onclick = async () => {
  const id = Number(el("editId").value || 0);
  if (!id) return;
  const res = await hostCall({ op: "remove", id });
  if (!res?.ok) return showStatus("editStatus", res?.message || "Не удалось удалить.", true);
  showView("listView");
  await loadEntries();
  showStatus("listStatus", "Запись удалена.");
};

refreshStatus();
