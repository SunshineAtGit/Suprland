/* ==========================================================================
   sꓵprland Landing Page: Interactive Before/After, Theme Lab, CLI & FX
   Compositor-only transforms, palette-matched status colors, accessible UI
   ========================================================================== */

(() => {
  const THEMES = {
    newyear: {
      label: "New Year (2027)",
      c1: "#FFF2B2",
      c2: "#E5B454",
      c3: "#C9932B",
      float1: "#F8F4EC",
      float2: "#C8BFA8",
      scratch1: "#F2C96B",
      scratch2: "#B8860B",
      inact: "#4A3F2B",
      statusOk: "#D6C58F",
      statusWarn: "#F0C46B",
      statusErr: "#E68A7E",
      presetLine: "theme = newyear",
    },
    "peach-neon": {
      label: "Peach Neon",
      c1: "#FF7E5F",
      c2: "#D946EF",
      c3: "#7C3AED",
      float1: "#93C5FD",
      float2: "#A5B4FC",
      scratch1: "#98C7A3",
      scratch2: "#7DB49A",
      inact: "#5C5450",
      statusOk: "#8CC5A2",
      statusWarn: "#F2B272",
      statusErr: "#F07582",
      presetLine: "theme = peach-neon",
    },
    catppuccin: {
      label: "Catppuccin",
      c1: "#F5C2E7",
      c2: "#CBA6F7",
      c3: "#89B4FA",
      float1: "#94E2D5",
      float2: "#89DCEB",
      scratch1: "#A6D6A8",
      scratch2: "#F5C89E",
      inact: "#5C565E",
      statusOk: "#A6D6A8",
      statusWarn: "#F5C89E",
      statusErr: "#E8899F",
      presetLine: "theme = catppuccin",
    },
    tokyo: {
      label: "Tokyo Night",
      c1: "#7AA2F7",
      c2: "#BB9AF7",
      c3: "#2AC3DE",
      float1: "#7DCFFF",
      float2: "#73DACA",
      scratch1: "#98C7A3",
      scratch2: "#7AA2F7",
      inact: "#54525E",
      statusOk: "#98C7A3",
      statusWarn: "#E5BA7D",
      statusErr: "#E07B91",
      presetLine: "theme = tokyo",
    },
    cyberpunk: {
      label: "Cyberpunk",
      c1: "#00F5D4",
      c2: "#F15BB5",
      c3: "#FEE440",
      float1: "#00BBF9",
      float2: "#9B5DE5",
      scratch1: "#7EF0CF",
      scratch2: "#FEE440",
      inact: "#5A535C",
      statusOk: "#7EF0CF",
      statusWarn: "#F5DA6A",
      statusErr: "#F56CB0",
      presetLine: "theme = cyberpunk",
    },
    nord: {
      label: "Nord",
      c1: "#88C0D0",
      c2: "#81A1C1",
      c3: "#B48EAD",
      float1: "#8FBCBB",
      float2: "#5E81AC",
      scratch1: "#9EC2A0",
      scratch2: "#88C0D0",
      inact: "#575558",
      statusOk: "#9EC2A0",
      statusWarn: "#E0BE89",
      statusErr: "#CC7D85",
      presetLine: "theme = nord",
    },
    mono: {
      label: "Mono",
      c1: "#F4EFEB",
      c2: "#AFA59F",
      c3: "#D8CFC9",
      float1: "#EFEAE6",
      float2: "#918781",
      scratch1: "#D8CFC9",
      scratch2: "#AFA59F",
      inact: "#5C5450",
      statusOk: "#D8CFC9",
      statusWarn: "#E5C4A1",
      statusErr: "#E6A89C",
      presetLine: "theme = mono",
    },
  };

  const WS_COUNTS = {
    1: "3 windows",
    2: "2 windows",
    3: "1 window",
    4: "empty",
    5: "empty",
  };

  const CLI_SNIPPETS = {
    suprctl: `<span class="hl-com"># Inspect live state as JSON</span>
suprctl status

<span class="hl-com"># Navigate &amp; arrange tiles</span>
suprctl workspace 2
suprctl dispatch movetoworkspace 3
suprctl focus r
suprctl swap l
suprctl splitratio 0.1

<span class="hl-com"># Monocle, pause, monitors &amp; scratchpad</span>
suprctl togglemonocle
suprctl togglepause
suprctl focusmonitor next
suprctl togglefloating
suprctl movetospecial
suprctl togglespecial
suprctl reload`,
    sha256: `<span class="hl-com"># PowerShell: verify v0.2.1 installer integrity</span>
Get-FileHash .\\Suprland-Setup.exe -Algorithm SHA256

<span class="hl-com"># Expected SHA-256 (GitHub Actions CI build):</span>
<span class="hl-hex">E3D4C49341BC4B5D14FF35C7A8FE2CE55B590261244603EE1BCE734D1CF86DB8</span>

<span class="hl-com"># Optional silent install / uninstall flags</span>
.\\Suprland-Setup.exe --silent
.\\Suprland-Setup.exe --uninstall --silent`,
    build: `<span class="hl-com">:: x64 Native Tools Command Prompt for VS</span>
git clone https://github.com/SunshineAtGit/Suprland.git
cd Suprland
build.bat

<span class="hl-com">:: Outputs (statically linked with /MT, zero runtime deps):</span>
<span class="hl-val">suprland.exe</span>
<span class="hl-val">suprctl.exe</span>
<span class="hl-val">Suprland-Setup.exe</span>`,
  };

  // ------------------------------------------------------------------------
  // 1. Hero Before / After Comparison Slider + Hyprland Focus Expand
  // ------------------------------------------------------------------------
  const showcaseShell = document.querySelector(".showcase-shell");
  const compareEl = document.getElementById("heroCompare");
  const badgeBefore = document.getElementById("badgeBefore");
  const badgeAfter = document.getElementById("badgeAfter");
  const snapButtons = Array.from(document.querySelectorAll(".snap-btn"));
  let currentPos = 50;
  let dragging = false;
  let introCancelled = false;
  let activeRaf = 0;

  // Toggle .is-in-focus bidirectionally as the showcase enters/leaves the viewport center
  // (matches hypr.land's hero video scale 0.9 -> 1 spring expansion; hover/focus also expands).
  if (showcaseShell) {
    const reduceMotionFocus = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    if (reduceMotionFocus) {
      showcaseShell.classList.add("is-in-focus");
    } else {
      const showcaseObserver = new IntersectionObserver(
        (entries) => {
          for (const entry of entries) {
            showcaseShell.classList.toggle("is-in-focus", entry.isIntersecting);
          }
        },
        { threshold: 0.48 }
      );
      showcaseObserver.observe(showcaseShell);
    }
  }

  function setSliderPos(pct, updateSnap = true) {
    const clamped = Math.max(0, Math.min(100, pct));
    currentPos = clamped;
    compareEl.style.setProperty("--pos", `${clamped}%`);
    compareEl.setAttribute("aria-valuenow", String(Math.round(clamped)));

    if (badgeBefore) badgeBefore.style.opacity = clamped < 18 ? "0" : "1";
    if (badgeAfter) badgeAfter.style.opacity = clamped > 82 ? "0" : "1";

    if (updateSnap) {
      snapButtons.forEach((b) => {
        const target = Number(b.dataset.snap);
        b.classList.toggle("active", Math.abs(target - clamped) < 4);
      });
    }
  }

  function animateSliderTo(target, duration = 420) {
    if (activeRaf) cancelAnimationFrame(activeRaf);
    const start = currentPos;
    const t0 = performance.now();
    function step(now) {
      const t = Math.min(1, (now - t0) / duration);
      const eased = 1 - Math.pow(1 - t, 3);
      setSliderPos(start + (target - start) * eased, t === 1);
      if (t < 1 && !dragging) {
        activeRaf = requestAnimationFrame(step);
      } else {
        activeRaf = 0;
      }
    }
    activeRaf = requestAnimationFrame(step);
  }

  function posFromClientX(clientX) {
    const rect = compareEl.getBoundingClientRect();
    return ((clientX - rect.left) / rect.width) * 100;
  }

  if (compareEl) {
    const cancelIntro = () => {
      introCancelled = true;
      if (activeRaf) {
        cancelAnimationFrame(activeRaf);
        activeRaf = 0;
      }
    };

    compareEl.addEventListener("pointerdown", (e) => {
      cancelIntro();
      dragging = true;
      compareEl.classList.add("is-dragging");
      compareEl.setPointerCapture(e.pointerId);
      setSliderPos(posFromClientX(e.clientX));
    });

    compareEl.addEventListener("pointermove", (e) => {
      if (!dragging) return;
      setSliderPos(posFromClientX(e.clientX));
    });

    const endDrag = () => {
      dragging = false;
      compareEl.classList.remove("is-dragging");
    };
    compareEl.addEventListener("pointerup", endDrag);
    compareEl.addEventListener("pointercancel", endDrag);

    compareEl.addEventListener("keydown", (e) => {
      cancelIntro();
      const step = e.shiftKey ? 12 : 4;
      if (e.key === "ArrowLeft") {
        e.preventDefault();
        setSliderPos(currentPos - step);
      } else if (e.key === "ArrowRight") {
        e.preventDefault();
        setSliderPos(currentPos + step);
      } else if (e.key === "Home") {
        e.preventDefault();
        setSliderPos(0);
      } else if (e.key === "End") {
        e.preventDefault();
        setSliderPos(100);
      }
    });

    snapButtons.forEach((btn) => {
      btn.addEventListener("click", () => {
        cancelIntro();
        animateSliderTo(Number(btn.dataset.snap), 420);
      });
    });

    // Subtle rAF entrance peek so visitors see the slider is interactive
    const reduceMotion = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    if (!reduceMotion) {
      document.addEventListener("visibilitychange", () => {
        if (document.hidden) cancelIntro();
      });
      setTimeout(() => {
        if (introCancelled || document.hidden) return;
        animateSliderTo(60, 480);
        setTimeout(() => {
          if (introCancelled || document.hidden) return;
          animateSliderTo(40, 620);
          setTimeout(() => {
            if (introCancelled || document.hidden) return;
            animateSliderTo(50, 460);
          }, 640);
        }, 520);
      }, 650);
    }
  }

  // ------------------------------------------------------------------------
  // 2. Live Theme Switcher + Config Generator (with outward-bleeding active line)
  // ------------------------------------------------------------------------
  const themeCodeEl = document.getElementById("themeCode");
  const themePills = Array.from(document.querySelectorAll(".theme-pill"));

  function renderThemeCode(t) {
    const strip = (h) => h.replace("#", "");
    return [
      `<span class="hl-com"># suprland.conf (${t.label})</span>`,
      `<span class="code-line-active"><span class="hl-key">${t.presetLine}</span></span>`,
      `<span class="hl-key">border_style</span> = <span class="hl-val">conic</span>`,
      `<span class="hl-key">border_size</span> = <span class="hl-val">3.0</span>`,
      `<span class="hl-key">border_radius</span> = <span class="hl-val">11.0</span>`,
      `<span class="hl-key">col_active_1</span> = <span class="hl-hex">${strip(t.c1)}</span>`,
      `<span class="hl-key">col_active_2</span> = <span class="hl-hex">${strip(t.c2)}</span>`,
      `<span class="hl-key">col_active_3</span> = <span class="hl-hex">${strip(t.c3)}</span>`,
      `<span class="hl-key">col_inactive</span> = <span class="hl-hex">${strip(t.inact)}</span>`,
      `<span class="hl-key">col_float_1</span> = <span class="hl-hex">${strip(t.float1)}</span>`,
      `<span class="hl-key">col_scratchpad_1</span> = <span class="hl-hex">${strip(t.scratch1)}</span>`,
      `<span class="hl-key">glow_size</span> = <span class="hl-val">18.0</span>`,
      `<span class="hl-key">glow_intensity</span> = <span class="hl-val">0.55</span>`,
      `<span class="hl-key">dim_inactive</span> = <span class="hl-val">0.08</span>`,
      `<span class="hl-key">dim_scratchpad</span> = <span class="hl-val">0.38</span>`,
    ].join("\n");
  }

  function applyTheme(key) {
    const t = THEMES[key];
    if (!t) return;
    const root = document.documentElement;
    root.dataset.theme = key;
    root.style.setProperty("--c1", t.c1);
    root.style.setProperty("--c2", t.c2);
    root.style.setProperty("--c3", t.c3);
    root.style.setProperty("--c-float-1", t.float1);
    root.style.setProperty("--c-float-2", t.float2);
    root.style.setProperty("--c-scratch-1", t.scratch1);
    root.style.setProperty("--c-scratch-2", t.scratch2);
    root.style.setProperty("--c-inact", t.inact);
    root.style.setProperty("--status-ok", t.statusOk);
    root.style.setProperty("--status-warn", t.statusWarn);
    root.style.setProperty("--status-err", t.statusErr);

    themePills.forEach((p) => {
      const active = p.dataset.themePick === key;
      p.classList.toggle("active", active);
      p.setAttribute("aria-selected", String(active));
    });

    if (themeCodeEl) themeCodeEl.innerHTML = renderThemeCode(t);
  }

  themePills.forEach((pill) => {
    pill.addEventListener("click", () => {
      applyTheme(pill.dataset.themePick);
      requestAnimationFrame(() => {
        if (typeof positionMockRing === "function" && focusedTile) {
          positionMockRing(focusedTile);
        }
      });
    });
  });
  applyTheme("newyear");

  // Subtle champagne-gold ambient embers (active only in New Year theme)
  const sparkleCanvas = document.getElementById("sparkleCanvas");
  const reduceMotionFx = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  const EMBER_COUNT = 38;
  const embers = [];
  let fxCtx = null;
  let fxW = 0;
  let fxH = 0;
  let fxRaf = 0;
  let lastFxTime = 0;

  function resizeFx() {
    if (!sparkleCanvas || !fxCtx) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    fxW = window.innerWidth;
    fxH = window.innerHeight;
    sparkleCanvas.width = Math.max(1, Math.floor(fxW * dpr));
    sparkleCanvas.height = Math.max(1, Math.floor(fxH * dpr));
    fxCtx.setTransform(dpr, 0, 0, dpr, 0, 0);
  }

  function initEmbers() {
    embers.length = 0;
    for (let i = 0; i < EMBER_COUNT; i++) {
      embers.push({
        x: Math.random() * fxW,
        y: Math.random() * fxH,
        r: 0.9 + Math.random() * 1.7,
        vy: -(0.22 + Math.random() * 0.42),
        vx: -0.14 + Math.random() * 0.28,
        a: 0.16 + Math.random() * 0.34,
        phase: Math.random() * Math.PI * 2,
        warm: i % 3 !== 0,
      });
    }
  }

  function syncFxLoop() {
    if (!sparkleCanvas || !fxCtx) return;
    const ambientOn =
      !reduceMotionFx &&
      document.documentElement.dataset.theme === "newyear" &&
      !document.hidden;
    if (ambientOn && !fxRaf) {
      lastFxTime = performance.now();
      fxRaf = requestAnimationFrame(drawFx);
    } else if (!ambientOn && fxRaf) {
      cancelAnimationFrame(fxRaf);
      fxRaf = 0;
      fxCtx.clearRect(0, 0, fxW, fxH);
    }
  }

  function drawFx(now) {
    if (!sparkleCanvas || !fxCtx || document.hidden || document.documentElement.dataset.theme !== "newyear") {
      if (fxCtx) fxCtx.clearRect(0, 0, fxW, fxH);
      fxRaf = 0;
      return;
    }
    const dt = Math.min(0.05, Math.max(0.001, (now - lastFxTime) / 1000));
    lastFxTime = now;
    const step = dt * 60;

    fxCtx.clearRect(0, 0, fxW, fxH);
    for (let i = 0; i < embers.length; i++) {
      const e = embers[i];
      e.phase += 0.024 * step;
      e.y += e.vy * step;
      e.x += (e.vx + Math.sin(e.phase) * 0.16) * step;
      if (e.y < -8) {
        e.y = fxH + 8;
        e.x = Math.random() * fxW;
      }
      if (e.x < -8) e.x = fxW + 8;
      if (e.x > fxW + 8) e.x = -8;
      const alpha = e.a * (0.65 + 0.35 * Math.sin(e.phase * 1.6));
      fxCtx.beginPath();
      fxCtx.arc(e.x, e.y, e.r, 0, Math.PI * 2);
      fxCtx.fillStyle = e.warm
        ? `rgba(229, 180, 84, ${alpha.toFixed(3)})`
        : `rgba(255, 242, 178, ${(alpha * 0.9).toFixed(3)})`;
      fxCtx.fill();
    }
    fxRaf = requestAnimationFrame(drawFx);
  }

  if (sparkleCanvas && !reduceMotionFx) {
    fxCtx = sparkleCanvas.getContext("2d");
    resizeFx();
    initEmbers();
    window.addEventListener("resize", resizeFx, { passive: true });
    document.addEventListener("visibilitychange", syncFxLoop);
    themePills.forEach((pill) => pill.addEventListener("click", syncFxLoop));
    syncFxLoop();
  }

  // 5-second frosted liquid-glass New Year countdown pill (Alt+C, button, load, theme switch)
  const countdownPill = document.getElementById("countdownPill");
  const countdownText = document.getElementById("countdownText");
  const countdownTriggerBtn = document.getElementById("countdownTriggerBtn");
  const targetMidnight = new Date(2027, 0, 1, 0, 0, 0).getTime();
  let countdownInterval = 0;
  let countdownHideTimer = 0;

  function formatCountdownMessage() {
    const remaining = targetMidnight - Date.now();
    if (remaining <= 0) return "2027";
    const totalSec = Math.floor(remaining / 1000);
    const days = Math.floor(totalSec / 86400);
    const hrs = Math.floor((totalSec % 86400) / 3600);
    const mins = Math.floor((totalSec % 3600) / 60);
    const secs = totalSec % 60;
    const pad = (n) => String(n).padStart(2, "0");
    const unit = (n, s, p) => (n === 1 ? s : p);
    return `${pad(days)} ${unit(days, "Day", "Days")}, ${pad(hrs)} ${unit(hrs, "Hour", "Hours")}, ${pad(mins)} ${unit(mins, "Minute", "Minutes")} and ${pad(secs)} ${unit(secs, "Second", "Seconds")} left till new year.`;
  }

  function hideCountdown() {
    if (countdownInterval) {
      clearInterval(countdownInterval);
      countdownInterval = 0;
    }
    if (countdownHideTimer) {
      clearTimeout(countdownHideTimer);
      countdownHideTimer = 0;
    }
    if (countdownPill) {
      countdownPill.classList.remove("is-visible");
      countdownPill.setAttribute("aria-hidden", "true");
    }
  }

  function showCountdown(durationMs = 5000) {
    if (!countdownPill || !countdownText) return;
    hideCountdown();
    countdownText.textContent = formatCountdownMessage();
    countdownPill.setAttribute("aria-hidden", "false");
    void countdownPill.offsetWidth;
    countdownPill.classList.add("is-visible");
    countdownInterval = setInterval(() => {
      countdownText.textContent = formatCountdownMessage();
    }, 1000);
    countdownHideTimer = setTimeout(hideCountdown, durationMs);
  }

  if (countdownTriggerBtn) {
    countdownTriggerBtn.addEventListener("click", () => showCountdown(5000));
  }

  themePills.forEach((pill) => {
    pill.addEventListener("click", () => {
      if (pill.dataset.themePick === "newyear") showCountdown(5000);
      else hideCountdown();
    });
  });

  // Alt+C countdown shortcut (separate from WM Alt+X global bind)
  document.addEventListener(
    "keydown",
    (e) => {
      const isC = e.key.toLowerCase() === "c" || e.code === "KeyC";
      if (e.altKey && !e.ctrlKey && !e.metaKey && isC) {
        e.preventDefault();
        showCountdown(5000);
      }
    },
    true
  );

  if (document.documentElement.dataset.theme === "newyear") {
    showCountdown(5000);
  }

  // ------------------------------------------------------------------------
  // 3. Interactive 5-Workspace Mock Desktop (Compositor Slide + Ring Glide)
  // ------------------------------------------------------------------------
  const mockDesktop = document.getElementById("mockDesktop");
  const mockRing = document.getElementById("mockRing");
  const mockHudTitle = document.getElementById("mockHudTitle");
  const mockHudSlider = document.getElementById("mockHudSlider");
  const mockWsButtons = Array.from(document.querySelectorAll(".mock-ws"));
  const mockStages = Array.from(document.querySelectorAll(".mock-ws-stage"));
  const mockSweep = document.getElementById("mockSweep");
  const mockScratchToggle = document.getElementById("mockScratchToggle");

  let currentWs = 1;
  let focusedTile = null;

  function positionMockRing(tile) {
    if (!mockDesktop || !mockRing) return;
    if (!tile) {
      mockRing.classList.add("is-hidden");
      return;
    }
    // Offset coordinates ignore CSS slide/scale transforms so alignment is exact.
    let left = 0;
    let top = 0;
    let node = tile;
    while (node && node !== mockDesktop) {
      left += node.offsetLeft;
      top += node.offsetTop;
      node = node.offsetParent;
    }
    mockRing.classList.remove("is-hidden");
    mockRing.style.transform = `translate3d(${left - 1.5}px, ${top - 1.5}px, 0)`;
    mockRing.style.width = `${tile.offsetWidth + 3}px`;
    mockRing.style.height = `${tile.offsetHeight + 3}px`;
  }

  function updateHudTitle(tile, ws) {
    if (!mockHudTitle) return;
    mockHudTitle.textContent = tile
      ? `Active: ${tile.dataset.title || "Desktop"}`
      : `Empty: Workspace ${ws}`;
  }

  function focusTileEl(tile, immediate = false) {
    const stage = mockStages.find((s) => Number(s.dataset.wsStage) === currentWs);
    if (stage) {
      stage.querySelectorAll(".mock-tile").forEach((t) => t.classList.toggle("is-focused", t === tile));
    }
    focusedTile = tile || null;
    if (immediate && mockRing) {
      const prevTrans = mockRing.style.transition;
      mockRing.style.transition = "none";
      positionMockRing(focusedTile);
      void mockRing.offsetWidth;
      mockRing.style.transition = prevTrans;
    } else {
      positionMockRing(focusedTile);
    }
    updateHudTitle(focusedTile, currentWs);
  }

  mockStages.forEach((stage) => {
    stage.querySelectorAll(".mock-tile").forEach((tile) => {
      tile.addEventListener("click", () => {
        if (Number(stage.dataset.wsStage) !== currentWs) return;
        focusTileEl(tile, false);
      });
    });
  });

  function switchMockWorkspace(targetWs) {
    if (targetWs === currentWs) return;
    const oldWs = currentWs;
    const goingRight = targetWs > oldWs;
    currentWs = targetWs;

    mockWsButtons.forEach((b) => {
      const wsNum = Number(b.dataset.ws);
      const isActive = wsNum === targetWs;
      b.classList.toggle("active", isActive);
      if (isActive) {
        b.setAttribute("aria-current", "true");
        b.setAttribute("aria-label", `Workspace ${wsNum} (active, ${WS_COUNTS[wsNum]})`);
      } else {
        b.removeAttribute("aria-current");
        b.setAttribute("aria-label", `Workspace ${wsNum} (${WS_COUNTS[wsNum]})`);
      }
    });

    if (mockHudSlider) {
      mockHudSlider.style.transform = `translate3d(${(targetWs - 1) * 32}px, 0, 0)`;
    }

    const oldStage = mockStages.find((s) => Number(s.dataset.wsStage) === oldWs);
    const newStage = mockStages.find((s) => Number(s.dataset.wsStage) === targetWs);

    if (mockRing) mockRing.classList.add("is-hidden");

    if (oldStage) {
      oldStage.classList.remove("is-active", "enter-from-left", "exit-to-left", "exit-to-right");
      oldStage.classList.add(goingRight ? "exit-to-left" : "exit-to-right");
    }

    if (newStage) {
      newStage.classList.remove("is-active", "exit-to-left", "exit-to-right", "enter-from-left");
      if (!goingRight) newStage.classList.add("enter-from-left");
      void newStage.offsetWidth;
      newStage.classList.remove("enter-from-left");
      newStage.classList.add("is-active");

      const firstTile = newStage.querySelector(".mock-tile.is-focused") || newStage.querySelector(".mock-tile");
      updateHudTitle(firstTile, targetWs);
      setTimeout(() => {
        if (currentWs === targetWs) focusTileEl(firstTile, true);
      }, 360);
    }

    if (mockSweep) {
      mockSweep.classList.remove("sweep-run");
      void mockSweep.offsetWidth;
      mockSweep.classList.add("sweep-run");
    }
  }

  mockWsButtons.forEach((btn) => {
    btn.addEventListener("click", () => switchMockWorkspace(Number(btn.dataset.ws)));
  });

  if (mockScratchToggle && mockDesktop) {
    mockScratchToggle.addEventListener("click", () => {
      const open = mockDesktop.classList.toggle("scratch-open");
      mockScratchToggle.textContent = open
        ? "Hide Scratchpad (Alt+`)"
        : "Toggle Scratchpad (Alt+`)";
    });
  }

  window.addEventListener("resize", () => positionMockRing(focusedTile));
  requestAnimationFrame(() => {
    const firstStage = mockStages.find((s) => Number(s.dataset.wsStage) === 1);
    focusTileEl(firstStage ? firstStage.querySelector(".mock-tile") : null, true);
  });

  // ------------------------------------------------------------------------
  // 4. CLI Code Tabs + Clipboard Copy Buttons
  // ------------------------------------------------------------------------
  const cliCodeEl = document.getElementById("cliCode");
  const cliTabs = Array.from(document.querySelectorAll(".code-tab"));

  function setCliTab(key) {
    cliTabs.forEach((t) => t.classList.toggle("active", t.dataset.cliTab === key));
    if (cliCodeEl && CLI_SNIPPETS[key]) cliCodeEl.innerHTML = CLI_SNIPPETS[key];
  }

  cliTabs.forEach((t) => t.addEventListener("click", () => setCliTab(t.dataset.cliTab)));
  setCliTab("suprctl");

  document.querySelectorAll("[data-copy-target]").forEach((btn) => {
    btn.addEventListener("click", async () => {
      const target = document.getElementById(btn.dataset.copyTarget);
      if (!target) return;
      const text = target.innerText.trim();
      try {
        await navigator.clipboard.writeText(text);
        const span = btn.querySelector("span") || btn;
        const orig = span.textContent;
        btn.classList.add("copied");
        span.textContent = "Copied";
        setTimeout(() => {
          btn.classList.remove("copied");
          span.textContent = orig;
        }, 1600);
      } catch (_) {}
    });
  });

  // ------------------------------------------------------------------------
  // 5. Bento Spotlight Hover Glow + Scroll Reveal + Compositor Progress Bar
  // ------------------------------------------------------------------------
  document.querySelectorAll(".bento-card").forEach((card) => {
    card.addEventListener("pointermove", (e) => {
      const r = card.getBoundingClientRect();
      card.style.setProperty("--mx", `${e.clientX - r.left}px`);
      card.style.setProperty("--my", `${e.clientY - r.top}px`);
    });
  });

  const reveals = Array.from(document.querySelectorAll(".reveal"));
  const observer = new IntersectionObserver(
    (entries) => {
      for (const entry of entries) {
        if (entry.isIntersecting) {
          entry.target.classList.add("in-view");
          observer.unobserve(entry.target);
        }
      }
    },
    { threshold: 0.04, rootMargin: "0px 0px -20px 0px" }
  );

  reveals.forEach((el) => observer.observe(el));

  const scrollProgress = document.getElementById("scrollProgress");
  let revealTick = false;
  function updateScrollState() {
    const vh = window.innerHeight;
    if (scrollProgress) {
      const maxScroll = Math.max(1, document.documentElement.scrollHeight - vh);
      const ratio = Math.max(0, Math.min(1, window.scrollY / maxScroll));
      scrollProgress.style.transform = `scaleX(${ratio})`;
    }
    for (const el of reveals) {
      if (!el.classList.contains("in-view") && el.getBoundingClientRect().top < vh + 40) {
        el.classList.add("in-view");
        observer.unobserve(el);
      }
    }
  }

  window.addEventListener("scroll", () => {
    if (revealTick) return;
    revealTick = true;
    requestAnimationFrame(() => {
      updateScrollState();
      revealTick = false;
    });
  }, { passive: true });
  updateScrollState();
})();
