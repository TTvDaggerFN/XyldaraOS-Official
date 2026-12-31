/* SPDX-License-Identifier: LicenseRef-XyldaraAI-Proprietary */
/* Xyldara AI (XYAI) 0.2.0 local web client. No external libraries, no inline HTML from model output. */
(() => {
  "use strict";

  const $ = (id) => document.getElementById(id);
  const messagesEl = $("messages");
  const welcome = $("welcome");

  const state = {
    status: null,
    models: null,
    streaming: false,
    messages: [],
    sessionId: null,
    view: "chat",
    started: false,
  };

  const VIEW_META = {
    chat: { title: "Chat", sub: "Local and authorized cloud conversation · version 0.2.0" },
    models: { title: "Models", sub: "Active route, local GGUF inventory, and provider models" },
    diagnostics: { title: "Diagnostics", sub: "Runtime, routing, tools, and task records" },
  };

  const CAPABILITY_LABELS = {
    chat: "Local chat",
    streaming: "Streaming replies",
    read_only_tools: "Read-only tools",
    advisory_planner: "Advisory planner",
    web_interface: "Local web interface",
    cloud: "Authorized cloud AI",
    persistent_memory: "Persistent memory",
    voice: "Voice input / speech",
    files: "File intelligence",
    image_generation: "Image generation",
    autopilot: "Xyldara AutoPilot",
    os_control: "Operating-system control",
  };

  // ---------------------------------------------------------------- DOM utils
  function el(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function shortModel(model) {
    const text = String(model || "");
    const parts = text.split(/[\\/]/);
    return parts[parts.length - 1] || text || "—";
  }

  function providerKind(name) {
    return name === "cloud" ? "cloud" : "local";
  }

  function modeLabel(mode) {
    if (mode === "cloud-preferred") return "cloud-preferred · cloud first, local fallback";
    if (mode === "auto") return "auto · local first, authorized cloud fallback";
    return "local-only · cloud disabled";
  }

  function privacyLabel(s) {
    const mode = s.mode || "local-only";
    const configured = Boolean(s.cloud && s.cloud.configured);
    if (mode === "cloud-preferred") {
      return configured ? "Cloud preferred · authorized" : "Cloud preferred · not configured";
    }
    if (mode === "auto") {
      return configured ? "Local first · cloud fallback" : "Local first · cloud off";
    }
    return "Local only · no cloud";
  }

  function shortJson(value) {
    let text;
    try {
      text = JSON.stringify(value || {});
    } catch (_) {
      text = "{}";
    }
    return text.length > 110 ? text.slice(0, 107) + "…" : text;
  }

  function formatBytes(bytes) {
    if (!bytes && bytes !== 0) return "—";
    const units = ["B", "KiB", "MiB", "GiB"];
    let value = Number(bytes);
    let unit = 0;
    while (value >= 1024 && unit < units.length - 1) {
      value /= 1024;
      unit += 1;
    }
    return (unit === 0 ? value : value.toFixed(0)) + " " + units[unit];
  }

  function scrollMessages() {
    messagesEl.scrollTop = messagesEl.scrollHeight;
  }

  function showError(message) {
    $("errorText").textContent = message || "Something went wrong.";
    $("errorBanner").hidden = false;
  }

  function hideError() {
    $("errorBanner").hidden = true;
  }

  function setCore(caption, thinking) {
    $("coreCaption").textContent = caption;
    $("core").classList.toggle("thinking", Boolean(thinking));
  }

  function updateSessionLabel() {
    $("sessionLabel").textContent = state.sessionId ? "Session " + state.sessionId : "Session —";
  }

  function updateClock() {
    const now = new Date();
    $("clockLabel").textContent = now.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" });
  }

  // --------------------------------------------------------- markdown (safe)
  function inlineNodes(text) {
    const frag = document.createDocumentFragment();
    const re = /(\*\*[^*]+\*\*|`[^`]+`)/g;
    let last = 0;
    let match;
    while ((match = re.exec(text)) !== null) {
      if (match.index > last) frag.append(document.createTextNode(text.slice(last, match.index)));
      const token = match[0];
      if (token.startsWith("**")) {
        const strong = el("strong");
        strong.textContent = token.slice(2, -2);
        frag.append(strong);
      } else {
        const code = el("code", "inline-code");
        code.textContent = token.slice(1, -1);
        frag.append(code);
      }
      last = re.lastIndex;
    }
    if (last < text.length) frag.append(document.createTextNode(text.slice(last)));
    return frag;
  }

  async function copyCode(button, code) {
    try {
      await navigator.clipboard.writeText(code);
      button.textContent = "Copied";
      setTimeout(() => { button.textContent = "Copy"; }, 1200);
    } catch (_) {
      button.textContent = "Select + copy";
    }
  }

  function renderMarkdown(target, text) {
    target.replaceChildren();
    const lines = String(text || "").split("\n");
    let index = 0;
    let paragraph = [];

    function flushParagraph() {
      if (!paragraph.length) return;
      const p = el("p");
      paragraph.forEach((line, i) => {
        if (i > 0) p.append(el("br"));
        p.append(inlineNodes(line));
      });
      target.append(p);
      paragraph = [];
    }

    while (index < lines.length) {
      const line = lines[index];
      const trimmed = line.trimStart();

      if (trimmed.startsWith("```")) {
        flushParagraph();
        const lang = trimmed.slice(3).trim() || "text";
        const codeLines = [];
        index += 1;
        while (index < lines.length && !lines[index].trimStart().startsWith("```")) {
          codeLines.push(lines[index]);
          index += 1;
        }
        if (index < lines.length) index += 1;
        const wrap = el("div", "code-block");
        const head = el("div", "code-head");
        head.append(el("span", "code-lang", lang));
        if (codeLines.length) {
          const copy = el("button", "code-copy", "Copy");
          copy.type = "button";
          copy.addEventListener("click", () => copyCode(copy, codeLines.join("\n")));
          head.append(copy);
        }
        wrap.append(head);
        const pre = el("pre");
        const code = el("code");
        code.textContent = codeLines.join("\n");
        pre.append(code);
        wrap.append(pre);
        target.append(wrap);
        continue;
      }

      if (!line.trim()) {
        flushParagraph();
        index += 1;
        continue;
      }

      const heading = line.match(/^(#{1,3})\s+(.*)$/);
      if (heading) {
        flushParagraph();
        const tag = heading[1].length === 1 ? "h3" : heading[1].length === 2 ? "h4" : "h5";
        const node = el(tag, "md-heading");
        node.append(inlineNodes(heading[2]));
        target.append(node);
        index += 1;
        continue;
      }

      if (/^\s*[-*•]\s+/.test(line)) {
        flushParagraph();
        const list = el("ul", "md-list");
        while (index < lines.length) {
          const item = lines[index].match(/^\s*[-*•]\s+(.*)$/);
          if (!item) break;
          const li = el("li");
          li.append(inlineNodes(item[1]));
          list.append(li);
          index += 1;
        }
        target.append(list);
        continue;
      }

      if (/^\s*\d+[.)]\s+/.test(line)) {
        flushParagraph();
        const list = el("ol", "md-list");
        while (index < lines.length) {
          const item = lines[index].match(/^\s*\d+[.)]\s+(.*)$/);
          if (!item) break;
          const li = el("li");
          li.append(inlineNodes(item[1]));
          list.append(li);
          index += 1;
        }
        target.append(list);
        continue;
      }

      paragraph.push(line);
      index += 1;
    }
    flushParagraph();
    if (!target.childNodes.length) target.append(el("p", "muted", "(empty reply)"));
  }

  // --------------------------------------------------------------- messages UI
  function renderPlan(container, plan) {
    if (!plan || !Array.isArray(plan.steps)) {
      container.hidden = true;
      return;
    }
    container.replaceChildren();
    const head = el("div", "plan-head");
    head.append(el("span", "plan-kicker", "Execution plan"));
    head.append(el("span", "plan-source", plan.source || "heuristic"));
    container.append(head);
    container.append(el("div", "plan-goal", plan.goal || "Plan"));
    const list = el("ol", "plan-steps");
    plan.steps.forEach((step, i) => {
      const li = el("li", "plan-step");
      li.append(el("span", "plan-num", String(i + 1).padStart(2, "0")));
      const text = el("span");
      const title = el("span", "plan-step-title", step.title || "Step");
      text.append(title);
      const badge = el("span", step.tool ? "step-badge tool" : "step-badge advisory", step.tool ? "tool: " + step.tool : "advisory");
      text.append(badge);
      if (step.description) text.append(el("span", "plan-step-desc", step.description));
      li.append(text);
      list.append(li);
    });
    container.append(list);
    container.hidden = false;
  }

  function appendMessage(role, text) {
    welcome.hidden = true;
    const article = el("article", "msg " + role);
    const avatar = el("div", "avatar", role === "assistant" ? "X" : "YOU");
    const content = el("div", "msg-content");
    content.append(el("div", "msg-head", role === "assistant" ? "Xyldara AI" : "You"));
    const plan = el("div", "plan-card");
    plan.hidden = true;
    const body = el("div", "msg-body");
    const meta = el("div", "msg-meta");
    meta.hidden = true;
    content.append(plan, body, meta);
    article.append(avatar, content);
    messagesEl.append(article);
    if (role === "user") {
      body.textContent = text;
    } else if (text) {
      renderMarkdown(body, text);
    } else {
      body.append(el("p", "muted", "Thinking…"));
    }
    scrollMessages();
    return { root: article, planEl: plan, plan, body, meta, text: text || "" };
  }

  // ------------------------------------------------------------- activity feed
  function addActivity(label, detail, kind) {
    const list = $("activity");
    const placeholder = list.querySelector(".activity-empty");
    if (placeholder) placeholder.remove();
    const item = el("li", "activity-item " + (kind || "info"));
    item.append(el("span", "activity-dot"));
    const text = el("div");
    text.append(el("div", "activity-label", label));
    if (detail) text.append(el("div", "activity-detail", detail));
    item.append(text);
    list.append(item);
    while (list.children.length > 14) list.firstElementChild.remove();
    list.scrollTop = list.scrollHeight;
  }

  function resetActivity(placeholderText) {
    const list = $("activity");
    list.replaceChildren();
    if (placeholderText) list.append(el("li", "activity-empty", placeholderText));
  }

  // ------------------------------------------------------------- event handling
  function setStreaming(on) {
    state.streaming = on;
    $("sendBtn").disabled = on;
    $("stopBtn").hidden = !on;
    $("promptInput").disabled = on;
    $("newChatBtn").disabled = on;
  }

  function handleEvent(event, ctx) {
    const d = event.data || {};
    switch (event.type) {
      case "turn_start":
        state.sessionId = d.session_id || state.sessionId;
        updateSessionLabel();
        $("taskState").textContent = "Running · " + (d.task_id || "");
        $("modelName").textContent = shortModel(d.model);
        $("modelProvider").textContent = (d.provider || "local") + " · " + providerKind(d.provider);
        $("routeBadge").textContent = providerKind(d.provider) === "cloud" ? "Cloud" : "Local";
        addActivity(
          "Task " + (d.task_id || "") + " started",
          (d.provider || "local") + " · " + ((d.intent && d.intent.intent) || "chat") + " · " + Math.round(((d.intent && d.intent.confidence) || 0) * 100) + "% intent",
          "running"
        );
        break;
      case "plan":
        ctx.plan = d.plan;
        renderPlan(ctx.planEl, d.plan);
        addActivity(
          "Plan ready · " + ((d.plan && d.plan.source) || "heuristic"),
          ((d.plan && d.plan.steps && d.plan.steps.length) || 0) + " step(s) · " + ((d.plan && d.plan.goal) || ""),
          "info"
        );
        break;
      case "tool_call":
        setCore("XYLDARA CORE · USING TOOL", true);
        addActivity(
          "Calling " + (d.tool || "tool"),
          (d.phase === "plan" ? "Plan step " + d.step + " · " : "") + shortJson(d.arguments),
          "tool"
        );
        break;
      case "tool_result":
        addActivity(
          (d.ok ? "Completed " : "Failed ") + (d.tool || "tool"),
          d.ok ? (d.permission || "auto") + " permission · " + Math.round(d.duration_ms || 0) + " ms" : (d.error || "tool failed"),
          d.ok ? "ok" : "fail"
        );
        setCore("XYLDARA CORE · THINKING", true);
        break;
      case "delta":
        ctx.text += d.text || "";
        renderMarkdown(ctx.body, ctx.text);
        ctx.root.classList.add("streaming");
        scrollMessages();
        break;
      case "done":
        finalizeDone(ctx, d);
        break;
      case "error":
        finalizeError(ctx, d);
        break;
      default:
        break;
    }
  }

  function finalizeDone(ctx, d) {
    ctx.text = d.text || ctx.text;
    renderMarkdown(ctx.body, ctx.text);
    ctx.root.classList.remove("streaming");
    const parts = [];
    if (d.model) parts.push(shortModel(d.model));
    if (d.duration_ms !== undefined && d.duration_ms !== null) parts.push(Math.round(d.duration_ms) + " ms");
    if (d.usage && d.usage.total_tokens) parts.push(d.usage.total_tokens + " tokens");
    if (d.tools_used && d.tools_used.length) parts.push(d.tools_used.length + " tool call" + (d.tools_used.length === 1 ? "" : "s"));
    ctx.meta.textContent = parts.join(" · ");
    ctx.meta.hidden = !parts.length;
    $("taskState").textContent = "Completed" + (d.task_id ? " · " + d.task_id : "");
    addActivity("Task completed", (d.task_id || "") + " · " + ((d.tools_used && d.tools_used.length) || 0) + " tool call(s)", "ok");
    if (d.context) {
      $("contextInfo").textContent =
        "Context " + d.context.context_chars + " / " + d.context.context_budget + " chars" +
        (d.context.compressed ? " · older history compressed" : "");
    }
    if (d.model) {
      $("modelName").textContent = shortModel(d.model);
      $("modelProvider").textContent = (d.provider || "local") + " · " + providerKind(d.provider);
      $("modelChip").textContent = shortModel(d.model);
      $("routeBadge").textContent = providerKind(d.provider) === "cloud" ? "Cloud" : "Local";
    }
    state.messages.push({ role: "assistant", content: ctx.text });
    setCore("XYLDARA CORE · READY", false);
    scrollMessages();
  }

  function finalizeError(ctx, d) {
    ctx.root.classList.remove("streaming");
    if (d.code === "cancelled") {
      if (!ctx.text) renderMarkdown(ctx.body, "Stopped.");
      $("taskState").textContent = "Cancelled";
      addActivity("Task cancelled", "Stopped before completion", "warn");
    } else {
      $("taskState").textContent = "Failed";
      addActivity("Error", d.message || "request failed", "fail");
      showError(d.message || "The request failed.");
      if (!ctx.text) {
        ctx.root.classList.add("failed");
        renderMarkdown(ctx.body, "I could not complete that request.");
      }
    }
    setCore("XYLDARA CORE · READY", false);
  }

  async function sendMessage(text) {
    if (state.streaming) return;
    hideError();
    welcome.hidden = true;
    state.messages.push({ role: "user", content: text });
    appendMessage("user", text);
    const ctx = appendMessage("assistant", "");
    ctx.userText = text;
    ctx.text = "";
    resetActivity();
    setStreaming(true);
    setCore("XYLDARA CORE · THINKING", true);
    $("taskState").textContent = "Starting…";
    let completed = false;
    try {
      const res = await fetch("/api/chat", {
        method: "POST",
        headers: { "Content-Type": "application/json", "Accept": "text/event-stream" },
        body: JSON.stringify({ message: text }),
      });
      if (!res.ok) {
        let message = "Request failed (HTTP " + res.status + ")";
        try {
          const body = await res.json();
          if (body && body.error) message = body.error;
        } catch (_) { /* keep default */ }
        throw new Error(message);
      }
      if (!res.body) throw new Error("This browser does not support streaming responses.");
      const reader = res.body.getReader();
      const decoder = new TextDecoder();
      let buffer = "";
      while (true) {
        const { value, done } = await reader.read();
        if (done) break;
        buffer += decoder.decode(value, { stream: true });
        let sep;
        while ((sep = buffer.indexOf("\n\n")) !== -1) {
          const block = buffer.slice(0, sep);
          buffer = buffer.slice(sep + 2);
          const data = block
            .split("\n")
            .filter((line) => line.startsWith("data:"))
            .map((line) => line.slice(5).trimStart())
            .join("\n");
          if (!data) continue;
          let event;
          try {
            event = JSON.parse(data);
          } catch (_) {
            continue;
          }
          if (event.type === "done") completed = true;
          handleEvent(event, ctx);
        }
      }
    } catch (error) {
      const message = error && error.message ? error.message : String(error);
      showError(message);
      $("taskState").textContent = "Failed";
      addActivity("Connection error", message, "fail");
      if (!ctx.text) {
        ctx.root.classList.add("failed");
        renderMarkdown(ctx.body, "I could not complete that request.");
      }
    } finally {
      ctx.root.classList.remove("streaming");
      setStreaming(false);
      if (!completed && $("taskState").textContent === "Failed") {
        setCore("XYLDARA CORE · READY", false);
      } else if (!state.streaming) {
        setCore("XYLDARA CORE · " + ($("taskState").textContent.startsWith("Cancelled") ? "IDLE" : "READY"), false);
      }
      $("promptInput").focus();
      setTimeout(refreshStatusQuiet, 500);
    }
  }

  function submitPrompt(text) {
    const value = String(text || "").trim();
    if (!value || state.streaming) return;
    $("promptInput").value = "";
    sendMessage(value);
  }

  // -------------------------------------------------------------- backend API
  async function fetchJSON(url, options) {
    const res = await fetch(url, options || { headers: { Accept: "application/json" } });
    if (!res.ok) {
      let message = "HTTP " + res.status;
      try {
        const body = await res.json();
        if (body && body.error) message = body.error;
      } catch (_) { /* keep default */ }
      throw new Error(message);
    }
    return res.json();
  }

  function addDiagRow(list, label, value) {
    list.append(el("dt", "", label));
    list.append(el("dd", "", value === null || value === undefined || value === "" ? "—" : String(value)));
  }

  function renderDiagnostics() {
    const s = state.status;
    if (!s) return;

    const diag = $("diagStatus");
    diag.replaceChildren();
    addDiagRow(diag, "Version", s.version);
    addDiagRow(diag, "Provider", s.provider);
    addDiagRow(diag, "Model", shortModel(s.model));
    addDiagRow(diag, "Mode", modeLabel(s.mode));
    const cloud = s.cloud || {};
    addDiagRow(
      diag,
      "Cloud route",
      cloud.enabled ? (cloud.configured ? "enabled and configured" : "enabled; key or model missing") : "disabled"
    );
    addDiagRow(diag, "Cloud endpoint", cloud.enabled ? (cloud.base_url || "—") : "—");
    addDiagRow(diag, "Cloud model", cloud.enabled ? (cloud.model || "—") : "—");
    addDiagRow(diag, "Streaming", s.streaming ? "enabled" : "disabled");
    addDiagRow(diag, "Planner", s.planner_enabled ? "enabled (advisory)" : "disabled");
    addDiagRow(diag, "Context budget", s.context_budget + " characters");
    addDiagRow(diag, "Runtime", s.runtime && s.runtime.runtime_path ? s.runtime.runtime_path : "—");
    addDiagRow(diag, "Model path", s.runtime && s.runtime.model_path ? s.runtime.model_path : "—");
    addDiagRow(diag, "Web server", "http://" + (s.web && s.web.host) + ":" + (s.web && s.web.port));
    addDiagRow(diag, "Uptime", s.web ? s.web.uptime_seconds + " s" : "—");

    const caps = $("diagCapabilities");
    caps.replaceChildren();
    const capabilities = s.capabilities || {};
    Object.keys(CAPABILITY_LABELS).forEach((key) => {
      const on = Boolean(capabilities[key]);
      const item = el("div", "cap-item " + (on ? "cap-on" : "cap-off"));
      item.append(el("span", "", CAPABILITY_LABELS[key]));
      item.append(el("span", "cap-state", on ? "Ready" : (key === "cloud" ? "Off" : "Later")));
      caps.append(item);
    });

    const notYet = $("diagNotYet");
    notYet.replaceChildren();
    (s.not_built_yet || s.not_in_0_1_0 || []).forEach((item) => notYet.append(el("li", "", item)));

    const tools = $("diagTools");
    tools.replaceChildren();
    (s.tools_detail || []).forEach((tool) => {
      const row = el("div", "tool-row");
      const head = el("div", "tool-head");
      head.append(el("span", "tool-name", tool.name));
      head.append(el("span", "mini-badge " + (tool.requires_approval ? "" : "accent"), tool.requires_approval ? "approval" : tool.permission));
      row.append(head);
      row.append(el("div", "tool-desc", tool.description));
      tools.append(row);
    });

    const tasks = $("diagTasks");
    tasks.replaceChildren();
    const recent = (s.recent_tasks || []).slice().reverse();
    if (!recent.length) {
      tasks.append(el("p", "muted", "No tasks yet."));
    } else {
      recent.forEach((task) => {
        const row = el("div", "task-row");
        const top = el("div", "task-top");
        top.append(el("span", "task-id", task.id));
        top.append(el("span", "task-state-badge " + (task.state || ""), task.state || "unknown"));
        row.append(top);
        row.append(el("div", "task-goal", task.goal || ""));
        const done = (task.steps || []).filter((step) => step.state === "done").length;
        const total = (task.steps || []).length;
        row.append(el("div", "task-meta", total + " step(s) · " + done + " done · " + (task.meta && task.meta.intent ? task.meta.intent : "chat")));
        tasks.append(row);
      });
    }
  }

  function renderStatus() {
    const s = state.status;
    if (!s) return;
    $("providerChip").textContent = (s.provider || "local") + " · online";
    $("providerChip").classList.remove("offline");
    $("providerChip").classList.add("online");
    $("modeChip").textContent = "mode · " + (s.mode || "local-only");
    $("modelChip").textContent = shortModel(s.model);
    $("modelName").textContent = shortModel(s.model);
    $("modelProvider").textContent = (s.provider || "local") + " · " + (s.mode || "local-only");
    $("routeBadge").textContent = providerKind(s.provider) === "cloud" ? "Cloud" : "Local";
    $("privacyText").textContent = privacyLabel(s);
    $("contextInfo").textContent = "Context budget: " + (s.context_budget || "—") + " chars";
    $("connectionText").textContent =
      "Backend ready · " + (s.provider || "local") + " · " + (s.mode || "local-only");
    $("connectionDot").classList.remove("offline");
    $("modelName").classList.remove("muted");
    if (!state.streaming) {
      $("taskState").textContent = s.active_task_id ? "Running · " + s.active_task_id : "Idle";
    }
    updateSessionLabel();
    renderDiagnostics();
  }

  async function loadStatus() {
    try {
      state.status = await fetchJSON("/api/status");
      renderStatus();
      return true;
    } catch (error) {
      $("providerChip").textContent = "Backend offline";
      $("providerChip").classList.add("offline");
      $("providerChip").classList.remove("online");
      $("connectionText").textContent = "Cannot reach the Xyldara AI backend";
      $("connectionDot").classList.add("offline");
      $("modelName").textContent = "—";
      setCore("XYLDARA CORE · OFFLINE", false);
      showError("Cannot reach the Xyldara AI backend. Start it with: ./xyai web (" + error.message + ")");
      return false;
    }
  }

  async function refreshStatusQuiet() {
    try {
      const data = await fetchJSON("/api/status");
      state.status = data;
      renderStatus();
    } catch (_) { /* keep the last good status */ }
  }

  async function loadSession() {
    try {
      const data = await fetchJSON("/api/session");
      state.sessionId = data.session_id || null;
      state.messages = Array.isArray(data.messages) ? data.messages : [];
      Array.from(messagesEl.children).forEach((child) => {
        if (child !== welcome) child.remove();
      });
      welcome.hidden = state.messages.length > 0;
      state.messages.forEach((message) => appendMessage(message.role, message.content || ""));
      updateSessionLabel();
    } catch (error) {
      if ($("errorBanner").hidden) showError("Could not load the chat session: " + error.message);
    }
  }

  async function newChat() {
    if (state.streaming) return;
    hideError();
    try {
      const data = await fetchJSON("/api/session/reset", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: "{}",
      });
      state.messages = [];
      state.sessionId = data.session ? data.session.session_id : null;
      Array.from(messagesEl.children).forEach((child) => {
        if (child !== welcome) child.remove();
      });
      welcome.hidden = false;
      resetActivity();
      $("taskState").textContent = "Idle";
      $("contextInfo").textContent = "Context budget: " + (state.status ? state.status.context_budget : "—") + " chars";
      setCore("XYLDARA CORE · READY", false);
      updateSessionLabel();
      scrollMessages();
      $("promptInput").focus();
    } catch (error) {
      showError("Could not start a new chat: " + error.message);
    }
  }

  async function stopGeneration() {
    if (!state.streaming) return;
    $("taskState").textContent = "Stopping…";
    try {
      await fetchJSON("/api/cancel", { method: "POST" });
    } catch (_) { /* the stream will end on its own or show an error */ }
  }

  // ------------------------------------------------------------- models view
  function renderModels(data) {
    const activeBox = $("modelsActive");
    activeBox.replaceChildren();
    activeBox.append(el("div", "active-name", shortModel(data.active)));
    activeBox.append(el("div", "active-meta", (data.provider || "local") + " · active provider"));
    if (data.active_path) activeBox.append(el("div", "active-path", data.active_path));
    $("modelsNote").textContent = data.note || "";

    const list = $("modelsList");
    list.replaceChildren();
    const models = Array.isArray(data.models) ? data.models : [];
    $("modelsCount").textContent = String(models.length);
    if (!models.length) {
      list.append(el("p", "muted", "No local models found. Run scripts/setup-local-ai.sh on the computer."));
      return;
    }
    models.forEach((model) => {
      const row = el("div", "model-row" + (model.active ? " is-active" : ""));
      const main = el("div", "model-main");
      main.append(el("div", "model-title", model.name || model.id));
      const bits = [model.source, model.quantization, model.size_bytes ? formatBytes(model.size_bytes) : null].filter(Boolean);
      main.append(el("div", "model-sub", bits.join(" · ")));
      if (model.path) main.append(el("div", "model-path", model.path));
      row.append(main);
      row.append(el("span", "mini-badge " + (model.active ? "accent" : ""), model.active ? "Active" : "Available"));
      list.append(row);
    });
  }

  async function loadModels() {
    const list = $("modelsList");
    list.replaceChildren(el("p", "muted", "Loading models…"));
    try {
      const data = await fetchJSON("/api/models");
      state.models = data;
      renderModels(data);
    } catch (error) {
      list.replaceChildren(el("p", "muted", "Could not load models: " + error.message));
    }
  }

  // ------------------------------------------------------------------- views
  function showView(name) {
    if (!VIEW_META[name]) name = "chat";
    state.view = name;
    document.querySelectorAll(".nav-btn").forEach((button) => {
      button.classList.toggle("is-active", button.dataset.view === name);
    });
    document.querySelectorAll(".view").forEach((section) => {
      section.classList.toggle("is-active", section.id === "view-" + name);
    });
    const meta = VIEW_META[name];
    $("viewTitle").textContent = meta.title;
    $("viewSub").textContent = meta.sub;
    if (name === "models") loadModels();
    if (name === "diagnostics") refreshStatusQuiet();
    if (name === "chat" && !state.streaming) $("promptInput").focus();
  }

  // ------------------------------------------------------------------- events
  function bindEvents() {
    document.querySelectorAll(".nav-btn").forEach((button) => {
      button.addEventListener("click", () => showView(button.dataset.view));
    });
    document.querySelectorAll(".suggestion").forEach((button) => {
      button.addEventListener("click", () => submitPrompt(button.dataset.prompt || ""));
    });
    $("composer").addEventListener("submit", (event) => {
      event.preventDefault();
      submitPrompt($("promptInput").value);
    });
    $("promptInput").addEventListener("keydown", (event) => {
      if (event.key === "Enter" && !event.shiftKey && !event.isComposing) {
        event.preventDefault();
        submitPrompt($("promptInput").value);
      }
    });
    $("stopBtn").addEventListener("click", stopGeneration);
    $("newChatBtn").addEventListener("click", newChat);
    $("errorClose").addEventListener("click", hideError);
    $("refreshModels").addEventListener("click", loadModels);
    $("refreshDiag").addEventListener("click", async () => {
      await refreshStatusQuiet();
      try {
        const tasks = await fetchJSON("/api/tasks");
        if (state.status) {
          state.status.recent_tasks = tasks.tasks || [];
          renderDiagnostics();
        }
      } catch (_) { /* status refresh already handled */ }
    });
  }

  async function init() {
    if (state.started) return;
    state.started = true;
    bindEvents();
    updateClock();
    setInterval(updateClock, 15000);
    await loadStatus();
    await loadSession();
    setCore("XYLDARA CORE · READY", false);
    if (state.status) $("promptInput").focus();
  }

  init();
})();
