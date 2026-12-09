// console.js: behaviour of the console layout
// (templates/console.html.inja). No framework and no build step.
//
// What the markup asks for, by attribute:
//
//   body[data-live-url]      polled for the shell's live values: the
//                            reply {text, state, show} is applied to
//                            every [data-live], [data-live-state] and
//                            [data-live-show] of that key.
//   [data-poll]              a region replaced by the fragment at that
//                            URL every data-poll-ms. [data-pausable]
//                            regions stop while the page is paused.
//                            It raises `console:polled` when it has
//                            been replaced, and is fetched at once on
//                            `console:poll-now`. With [data-flash] the
//                            rows whose [data-sig] changed light up.
//   [data-plot-url]          a uPlot time series fed from that URL.
//   [data-seg]               a segmented control that sets a query
//                            parameter (the time range).
//   [data-filter], [data-chips]  the free filter and its key=value
//                            chips; both live in the page's URL.
//   table[data-keys]         rows move with j/k, Enter opens the
//                            inspector ([data-inspector]), Esc closes.
//   [data-nav]               a navigation target the command field
//                            finds; [data-key] makes it `g <key>`.
//   [data-post]              a button (or a form) that POSTs JSON to
//                            that URL with the session's CSRF token:
//                            the form's named fields, plus data-body.
//                            The reply {ok, next, error} reloads the
//                            page, goes to `next`, or shows `error`
//                            in the nearest [data-error].
//                            [data-confirm] asks first, in the console's
//                            own dialog (see ask()), with
//                            data-confirm-text, -effect, -kind, -ok.
//   [data-choice]            a segmented control that is a choice of
//                            one: its buttons carry data-value, the
//                            pressed one is the value, and a click
//                            raises `console:choice` {name, value}.
//   [data-file]              a file control: the console's button
//                            ([data-file-choose]) opens the input's
//                            own dialog, [data-file-name] says which
//                            file was chosen, and a file dropped on
//                            the control is chosen. The input raises
//                            `change` as it always did.
//   time[data-ts]            a moment, in epoch seconds, written the
//                            way the user asked for it (relative or
//                            absolute, the browser's zone or UTC);
//                            data-ts-form is `time`, `datetime` (the
//                            default) or `date`. What the server wrote
//                            inside stays when there is no script.
//   [data-n]                 a number, as decimal text, written the way
//                            the user reads numbers (numbers.js);
//                            data-nk is its kind: count (the default),
//                            rate, bytes, bits. Written again when it
//                            arrives in a fragment and when the choice
//                            changes; its exact value is in a tip
//                            (hover, focus, or a long press) and is
//                            what a copy of it gives; a table sorts it
//                            by the number (select.js).
//
// What the signed-in user chose is in <meta name="einheit-prefs">, put
// there by the product (see the layout's header), and is
// `Console.prefs`. `Console.setPref(key, value)` applies a change to
// this page at once; saving it is the product's own request. With
// `prefs.fresh` (nothing is kept for this user yet) a light theme this
// browser remembers from before is carried over to the account once.
(function () {
  'use strict';

  var doc = document;
  var root = doc.documentElement;

  function $(sel, el) { return (el || doc).querySelector(sel); }
  function $$(sel, el) {
    return Array.prototype.slice.call((el || doc).querySelectorAll(sel));
  }
  function cssVar(name) {
    return getComputedStyle(root).getPropertyValue(name).trim();
  }

  // ---- the page's query: range, filter, chips -----------------------

  var CHIP_KEYS = ['zone', 'src', 'dst', 'port', 'rule', 'proto', 'state'];

  function params() { return new URLSearchParams(location.search); }
  function setParams(p) {
    var q = p.toString();
    history.replaceState(null, '', location.pathname + (q ? '?' + q : ''));
    refreshAll();
  }
  function withQuery(url) {
    var q = params().toString();
    if (!q) return url;
    return url + (url.indexOf('?') < 0 ? '?' : '&') + q;
  }

  // ---- what the user chose -----------------------------------------------

  // The product's stored preferences, or null when it keeps none.
  var prefs = (function () {
    var el = $('meta[name="einheit-prefs"]');
    if (!el) return null;
    try { return JSON.parse(el.content) || null; } catch (e) { return null; }
  })();

  function timePref(key, fallback) {
    return prefs && prefs.time && prefs.time[key] || fallback;
  }

  // ---- theme ---------------------------------------------------------

  var systemLight = window.matchMedia
      ? window.matchMedia('(prefers-color-scheme: light)') : null;

  // `choice` is dark, light or system; what is drawn is dark or light.
  function themeOf(choice) {
    if (choice === 'system') {
      return systemLight && systemLight.matches ? 'light' : 'dark';
    }
    return choice === 'light' ? 'light' : 'dark';
  }

  function setTheme(choice) {
    var t = themeOf(choice);
    root.dataset.theme = t;
    if (prefs) {
      // The product keeps the choice; the browser's own store would
      // only disagree with it on the next machine.
      prefs.theme = choice;
      root.dataset.themePref = choice;
    } else {
      try { localStorage.setItem('einheit:theme', t); } catch (e) { /* off */ }
    }
    $$('[data-theme-label]').forEach(function (el) {
      el.textContent = t === 'dark' ? 'Light theme' : 'Dark theme';
    });
    $$('[data-theme-icon] use').forEach(function (el) {
      el.setAttribute('href', '/assets/console/icons.svg#' +
                              (t === 'dark' ? 'sun' : 'moon'));
    });
    plots.forEach(function (p) { p.rebuild(); });
    doc.dispatchEvent(new CustomEvent('console:theme', { detail: t }));
  }

  // Apply one preference to this page now. Saving is the caller's.
  function setPref(key, value) {
    if (key === 'theme') { setTheme(value); return; }
    if (!prefs) return;
    if (key === 'density') {
      prefs.density = value;
      root.dataset.density = value;
      plots.forEach(function (p) { p.rebuild(); });
      return;
    }
    if (key === 'time_style' || key === 'time_zone') {
      prefs.time = prefs.time || {};
      prefs.time[key === 'time_style' ? 'style' : 'zone'] = value;
      renderTimes(doc);
      return;
    }
    if (key === 'num_style' || key === 'num_group' || key === 'num_bytes') {
      setNumbers(key, value);
      return;
    }
    prefs[key] = value;
  }

  // A theme chosen in this browser before the product kept
  // preferences: carried over to the account once, when the product
  // says nothing is kept for this user yet (`prefs.fresh`), and then
  // forgotten here.
  function carryOverTheme() {
    if (!prefs || !prefs.save_url) return;
    try {
      var old = localStorage.getItem('einheit:theme');
      if (old === null) return;
      localStorage.removeItem('einheit:theme');
      if (prefs.fresh && old === 'light' && prefs.theme !== 'light') {
        setTheme('light');
        postJson(prefs.save_url, { theme: 'light' });
      }
    } catch (e) { /* no storage: nothing to carry */ }
  }

  // The theme button of the account menu: the other theme, kept by the
  // product when it keeps preferences.
  function toggleTheme() {
    var next = root.dataset.theme === 'light' ? 'dark' : 'light';
    setTheme(next);
    if (prefs && prefs.save_url) {
      postJson(prefs.save_url, { theme: next });
    }
  }

  // ---- numbers --------------------------------------------------------------

  var Numbers = window.ConsoleNumbers;

  function numberText(el) {
    return Numbers.format(el.dataset.n, el.dataset.nk || 'count',
                          Numbers.current());
  }

  function numberExact(el) {
    return Numbers.exact(el.dataset.n, el.dataset.nk || 'count',
                         Numbers.current());
  }

  // Write every number of a scope the way the user reads numbers. What
  // the server wrote is already that (it renders with the same
  // choices), unless the scope came from a fragment pushed to everyone.
  function renderNumbers(scope) {
    if (!Numbers) return;
    var list = scope.matches && scope.matches('[data-n]') ? [scope]
                                                           : [];
    list = list.concat($$('[data-n]', scope));
    list.forEach(function (el) {
      // What is not a number stays as the server wrote it.
      if (!Numbers.isNumber(el.dataset.n)) return;
      var t = numberText(el);
      if (el.textContent !== t) el.textContent = t;
    });
  }

  // A choice of the Numbers preferences, on this page now: `numbers`
  // in the preferences is {style, group (the separator), group_pref,
  // browser_group, bytes}.
  function setNumbers(key, value) {
    var n = prefs.numbers = prefs.numbers || {};
    if (key === 'num_style') n.style = value;
    if (key === 'num_bytes') n.bytes = value;
    if (key === 'num_group') {
      n.group_pref = value;
      n.group = Numbers.groupOf(value, n.browser_group || ',');
    }
    Numbers.setCurrent({ style: n.style, group: n.group, bytes: n.bytes });
    renderNumbers(doc.body);
    if (window.ConsoleWidgets && window.ConsoleWidgets.renumber) {
      window.ConsoleWidgets.renumber(doc);
    }
    plots.forEach(function (p) { p.rebuild(); });
  }

  // Numbers that arrive later (a polled region, a fragment pushed over
  // the socket) are written the user's way before they are painted: a
  // mutation observer runs before the next frame.
  function initNumbers() {
    if (!Numbers) return;
    renderNumbers(doc.body);
    new MutationObserver(function (records) {
      records.forEach(function (r) {
        Array.prototype.forEach.call(r.addedNodes, function (node) {
          if (node.nodeType === 1) renderNumbers(node);
        });
      });
    }).observe(doc.body, { childList: true, subtree: true });
  }

  // A copy of numbers gives their exact values: the selection's text
  // with every number in it that is written short written whole.
  function initNumberCopy() {
    if (!Numbers) return;
    doc.addEventListener('copy', function (e) {
      var sel = window.getSelection();
      if (!sel || sel.isCollapsed || !e.clipboardData) return;
      var text = sel.toString();
      var at = function (node) {
        var el = node && (node.nodeType === 1 ? node : node.parentElement);
        return el && el.closest ? el.closest('[data-n]') : null;
      };
      var one = at(sel.anchorNode);
      var out;
      if (one && one === at(sel.focusNode) && Numbers.isNumber(one.dataset.n)) {
        out = numberExact(one);
      } else {
        var changed = false;
        var from = 0;
        out = '';
        $$('[data-n]').forEach(function (el) {
          if (!sel.containsNode(el, false) || !Numbers.isNumber(el.dataset.n)) {
          return;
        }
          var shown = el.textContent;
          var i = text.indexOf(shown, from);
          if (i < 0) return;
          var whole = numberExact(el);
          out += text.slice(from, i) + whole;
          from = i + shown.length;
          changed = changed || whole !== shown;
        });
        if (!changed) return;
        out += text.slice(from);
      }
      e.clipboardData.setData('text/plain', out);
      e.preventDefault();
    });
  }

  // ---- moments --------------------------------------------------------------

  function two(n) { return (n < 10 ? '0' : '') + n; }

  // The parts of a moment in the zone the user asked for.
  function partsOf(d) {
    if (timePref('zone', 'browser') === 'utc') {
      return { y: d.getUTCFullYear(), mo: d.getUTCMonth() + 1,
               d: d.getUTCDate(), h: d.getUTCHours(),
               mi: d.getUTCMinutes(), s: d.getUTCSeconds() };
    }
    return { y: d.getFullYear(), mo: d.getMonth() + 1, d: d.getDate(),
             h: d.getHours(), mi: d.getMinutes(), s: d.getSeconds() };
  }

  // Always 24 hours; `form` is time, datetime or date. UTC says so.
  function absoluteTime(ts, form) {
    var p = partsOf(new Date(ts * 1000));
    var day = p.y + '-' + two(p.mo) + '-' + two(p.d);
    var clock = two(p.h) + ':' + two(p.mi) + ':' + two(p.s);
    var utc = timePref('zone', 'browser') === 'utc' ? ' UTC' : '';
    if (form === 'date') return day;
    if (form === 'time') return clock + utc;
    return day + ' ' + clock + utc;
  }

  function relativeTime(ts, now) {
    var s = Math.round(now - ts);
    var ahead = s < 0;
    s = Math.abs(s);
    var text = s < 5 ? '' : s < 90 ? s + ' s'
        : s < 5400 ? Math.round(s / 60) + ' min'
        : s < 129600 ? Math.round(s / 3600) + ' h'
        : Math.round(s / 86400) + ' d';
    if (!text) return 'just now';
    return ahead ? 'in ' + text : text + ' ago';
  }

  function formatTime(ts, form) {
    if (timePref('style', 'absolute') === 'relative') {
      return relativeTime(ts, Date.now() / 1000);
    }
    return absoluteTime(ts, form);
  }

  function renderTimes(scope) {
    $$('time[data-ts]', scope).forEach(function (el) {
      var ts = Number(el.dataset.ts);
      if (!isFinite(ts) || ts <= 0) return;
      el.textContent = formatTime(ts, el.dataset.tsForm || 'datetime');
      // Whichever is shown, the other is one hover away.
      el.title = absoluteTime(ts, 'datetime');
      el.setAttribute('datetime', new Date(ts * 1000).toISOString());
    });
  }

  function initTimes() {
    renderTimes(doc);
    doc.addEventListener('console:polled', function (e) {
      renderTimes(e.target && e.target.querySelectorAll ? e.target : doc);
    });
    every(20000, function () {
      if (timePref('style', 'absolute') === 'relative') renderTimes(doc);
    });
  }

  // ---- a choice of one -------------------------------------------------------

  function choose(btn) {
    var seg = btn.closest('[data-choice]');
    if (btn.disabled || seg.hasAttribute('aria-disabled')) return;
    $$('button[data-value]', seg).forEach(function (b) {
      b.setAttribute('aria-pressed', b === btn ? 'true' : 'false');
    });
    seg.dataset.chosen = btn.dataset.value;
    seg.dispatchEvent(new CustomEvent('console:choice', {
      bubbles: true,
      detail: { name: seg.dataset.choice, value: btn.dataset.value },
    }));
  }

  // ---- menus ----------------------------------------------------------

  function closeMenus(except) {
    $$('.c-menu').forEach(function (m) {
      if (m !== except) m.hidden = true;
    });
    $$('[aria-expanded="true"]').forEach(function (b) {
      if (!except || b.getAttribute('aria-controls') !== except.id) {
        b.setAttribute('aria-expanded', 'false');
      }
    });
  }

  // ---- command field ---------------------------------------------------

  var cmd = { input: null, menu: null, items: [], at: 0 };

  function navTargets() {
    return $$('[data-nav]').map(function (a) {
      return {
        label: a.dataset.nav,
        href: a.getAttribute('href'),
        key: a.dataset.key || '',
      };
    });
  }

  function renderCmd() {
    var q = cmd.input.value.trim().toLowerCase();
    var words = q.split(/\s+/).filter(Boolean);
    cmd.items = navTargets().filter(function (t) {
      var hay = t.label.toLowerCase();
      return words.every(function (w) { return hay.indexOf(w) >= 0; });
    });
    if (cmd.at >= cmd.items.length) cmd.at = 0;
    cmd.menu.textContent = '';
    if (!cmd.items.length) {
      var none = doc.createElement('div');
      none.className = 'c-menu-empty';
      none.textContent = 'No page matches. Commands arrive with the ' +
                         'change pipeline.';
      cmd.menu.appendChild(none);
    }
    cmd.items.forEach(function (t, i) {
      var a = doc.createElement('a');
      a.className = 'c-menu-item';
      a.href = t.href;
      a.setAttribute('role', 'option');
      a.setAttribute('aria-selected', i === cmd.at ? 'true' : 'false');
      a.textContent = t.label;
      if (t.key) {
        var hint = doc.createElement('span');
        hint.className = 'c-hint';
        hint.textContent = 'g ' + t.key;
        a.appendChild(hint);
      }
      cmd.menu.appendChild(a);
    });
    cmd.menu.hidden = false;
  }

  function initCmd() {
    cmd.input = $('[data-cmd]');
    cmd.menu = $('#c-cmd-menu');
    if (!cmd.input || !cmd.menu) return;
    cmd.input.addEventListener('focus', function () {
      closeMenus(cmd.menu);
      renderCmd();
    });
    cmd.input.addEventListener('input', function () {
      cmd.at = 0;
      renderCmd();
    });
    cmd.input.addEventListener('keydown', function (e) {
      if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
        e.preventDefault();
        var n = cmd.items.length || 1;
        cmd.at = (cmd.at + (e.key === 'ArrowDown' ? 1 : n - 1)) % n;
        renderCmd();
      } else if (e.key === 'Enter') {
        e.preventDefault();
        if (cmd.items[cmd.at]) location.href = cmd.items[cmd.at].href;
      } else if (e.key === 'Escape') {
        e.stopPropagation();
        cmd.input.value = '';
        cmd.menu.hidden = true;
        cmd.input.blur();
      }
    });
  }

  // ---- live shell values -------------------------------------------------

  function applyLive(j) {
    Object.keys(j.text || {}).forEach(function (k) {
      $$('[data-live="' + k + '"]').forEach(function (el) {
        // A number ({n: {key: decimal text}}) is written by this page,
        // the way the user reads numbers; anything else as sent.
        var n = j.n && j.n[k];
        if (Numbers && typeof n === 'string' && n !== '') {
          el.dataset.n = n;
          if (j.nk && j.nk[k]) el.dataset.nk = j.nk[k];
          var t = numberText(el);
          if (el.textContent !== t) el.textContent = t;
          return;
        }
        delete el.dataset.n;
        if (el.textContent !== j.text[k]) el.textContent = j.text[k];
      });
    });
    Object.keys(j.state || {}).forEach(function (k) {
      $$('[data-live-state="' + k + '"]').forEach(function (el) {
        el.dataset.state = j.state[k];
      });
    });
    Object.keys(j.show || {}).forEach(function (k) {
      $$('[data-live-show="' + k + '"]').forEach(function (el) {
        el.hidden = !j.show[k];
      });
    });
  }

  function getJson(url) {
    return fetch(url, {
      headers: { 'Accept': 'application/json' },
      credentials: 'same-origin',
    }).then(function (r) {
      if (r.status === 401) { location.href = '/login'; }
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return r.json();
    });
  }

  function getText(url) {
    return fetch(url, {
      headers: { 'HX-Request': 'true' },
      credentials: 'same-origin',
    }).then(function (r) {
      if (r.status === 401) { location.href = '/login'; }
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return r.text();
    });
  }

  function every(ms, fn) {
    fn();
    return setInterval(function () {
      if (!doc.hidden) fn();
    }, ms);
  }

  function initLive() {
    var url = doc.body.dataset.liveUrl;
    if (!url) return;
    every(2000, function () {
      getJson(url).then(applyLive).catch(function () {
        applyLive({
          text: { fd: 'the dashboard is not answering' },
          state: { fd: 'bad', node: 'bad' },
        });
      });
    });
  }

  // A countdown ([data-countdown], m:ss) goes down by itself between
  // two answers of the live poll, which writes the box's own value
  // over it; the pending bar's line ([data-total] seconds) runs out
  // with it.
  function initCountdowns() {
    if (!$('[data-countdown]')) return;
    function seconds(t) {
      var m = /^(\d+):(\d\d)$/.exec((t || '').trim());
      return m ? (+m[1]) * 60 + (+m[2]) : -1;
    }
    function text(s) {
      return Math.floor(s / 60) + ':' + ('0' + s % 60).slice(-2);
    }
    function track() {
      $$('.c-pending[data-total]').forEach(function (bar) {
        var c = $('[data-countdown]', bar);
        var total = +bar.dataset.total;
        var s = c ? seconds(c.textContent) : -1;
        if (!total || s < 0) return;
        bar.style.setProperty('--c-left',
            Math.max(0, Math.min(100, 100 * s / total)) + '%');
      });
    }
    track();
    setInterval(function () {
      $$('[data-countdown]').forEach(function (el) {
        var s = seconds(el.textContent);
        if (s > 0) el.textContent = text(s - 1);
      });
      track();
    }, 1000);
  }

  function initClock() {
    var el = $('[data-clock]');
    if (!el) return;
    var local = new Intl.DateTimeFormat(undefined, {
      hour: '2-digit', minute: '2-digit', second: '2-digit',
      hour12: false, timeZoneName: 'short',
    });
    every(1000, function () {
      // In the zone every other moment on the page is written in.
      el.textContent = timePref('zone', 'browser') === 'utc'
          ? absoluteTime(Date.now() / 1000, 'time')
          : local.format(new Date());
    });
  }

  // ---- polled regions ------------------------------------------------------

  var paused = false;
  var polls = [];

  function restoreSelection(el) {
    var id = el.dataset.selected;
    if (!id) return;
    var row = $('tr[data-row="' + CSS.escape(id) + '"]', el);
    if (row) row.setAttribute('aria-selected', 'true');
  }

  // A live region's rows by what they show ([data-sig]), so the rows
  // that changed between two fetches can be lit up ([data-flash]).
  function sigsOf(el) {
    var out = {};
    $$('tr[data-sig]', el).forEach(function (tr) {
      out[tr.dataset.row || tr.dataset.sig] = tr.dataset.sig;
    });
    return out;
  }

  function flashChanged(el, was) {
    $$('tr[data-sig]', el).forEach(function (tr) {
      var key = tr.dataset.row || tr.dataset.sig;
      if (was[key] === tr.dataset.sig) return;
      tr.classList.add('c-flash');
      setTimeout(function () { tr.classList.remove('c-flash'); }, 1700);
    });
  }

  function Poll(el) {
    this.el = el;
    this.flash = el.hasAttribute('data-flash');
    this.url = el.dataset.poll;
    this.ms = parseInt(el.dataset.pollMs || '2000', 10);
    this.pausable = el.hasAttribute('data-pausable');
    this.busy = false;
    var self = this;
    this.timer = setInterval(function () {
      if (!doc.hidden) self.tick(false);
    }, this.ms);
  }
  Poll.prototype.tick = function (force) {
    if (this.busy || (this.pausable && paused && !force)) return;
    var self = this;
    this.busy = true;
    getText(withQuery(this.url)).then(function (html) {
      self.busy = false;
      if (self.pausable && paused && !force) return;
      if (html === self.last) return;
      var first = self.last === undefined;
      self.last = html;
      var was = self.flash ? sigsOf(self.el) : null;
      self.el.innerHTML = html;
      if (was && !first) flashChanged(self.el, was);
      restoreSelection(self.el);
      self.el.removeAttribute('data-stale');
      // For what a page keeps about a region across its refreshes
      // (select.js: the column a live table is sorted by).
      self.el.dispatchEvent(new CustomEvent('console:polled',
                                            { bubbles: true }));
    }).catch(function () {
      self.busy = false;
      self.el.setAttribute('data-stale', 'true');
    });
  };

  function initPolls() {
    $$('[data-poll]').forEach(function (el) {
      var p = new Poll(el);
      polls.push(p);
      // Something pushed says the region changed: fetch it now rather
      // than at the next tick.
      el.addEventListener('console:poll-now', function () { p.tick(true); });
    });
  }

  function refreshAll() {
    polls.forEach(function (p) { p.tick(true); });
    plots.forEach(function (p) { p.load(); });
    renderChips();
    syncControls();
  }

  function setPaused(on) {
    paused = on;
    $$('[data-pause]').forEach(function (b) {
      b.setAttribute('aria-pressed', on ? 'true' : 'false');
      var label = $('[data-pause-label]', b);
      if (label) label.textContent = on ? 'Resume' : 'Pause';
      var use = $('use', b);
      if (use) {
        use.setAttribute('href', '/assets/console/icons.svg#' +
                                 (on ? 'play' : 'pause'));
      }
    });
    $$('[data-live-dot]').forEach(function (d) {
      d.dataset.state = on ? 'paused' : 'live';
    });
    $$('[data-live-word]').forEach(function (d) {
      d.textContent = on ? 'paused' : 'live';
    });
    if (!on) refreshAll();
  }

  // ---- range, filter, chips -----------------------------------------------

  function syncControls() {
    var p = params();
    $$('[data-seg]').forEach(function (seg) {
      var cur = p.get(seg.dataset.seg) || seg.dataset.default || '';
      $$('button', seg).forEach(function (b) {
        b.setAttribute('aria-pressed',
                       b.dataset.value === cur ? 'true' : 'false');
      });
    });
    $$('[data-range-label]').forEach(function (el) {
      el.textContent = p.get('range') || el.dataset.default || '';
    });
  }

  function renderChips() {
    var box = $('[data-chips]');
    if (!box) return;
    var p = params();
    box.textContent = '';
    CHIP_KEYS.forEach(function (k) {
      p.getAll(k).forEach(function (v) {
        var chip = doc.createElement('span');
        chip.className = 'c-chip';
        chip.textContent = k + ' = ' + v + ' ';
        var x = doc.createElement('button');
        x.type = 'button';
        x.setAttribute('aria-label', 'Remove filter ' + k + ' ' + v);
        x.textContent = '×';
        x.addEventListener('click', function () {
          var q = params();
          var rest = q.getAll(k).filter(function (o) { return o !== v; });
          q.delete(k);
          rest.forEach(function (o) { q.append(k, o); });
          setParams(q);
        });
        chip.appendChild(x);
        box.appendChild(chip);
      });
    });
  }

  function addChip(k, v) {
    var q = params();
    if (q.getAll(k).indexOf(v) < 0) q.append(k, v);
    setParams(q);
  }

  function initFilter() {
    var input = $('[data-filter]');
    if (!input) return;
    input.value = params().get('q') || '';
    var timer = null;
    function apply() {
      var q = params();
      if (input.value.trim()) {
        q.set('q', input.value.trim());
      } else {
        q.delete('q');
      }
      setParams(q);
    }
    input.addEventListener('input', function () {
      clearTimeout(timer);
      timer = setTimeout(apply, 250);
    });
    input.addEventListener('keydown', function (e) {
      if (e.key === 'Enter') {
        // `key=value` becomes a chip; anything else stays free text.
        var m = input.value.trim().match(/^(\w+)\s*=\s*(\S+)$/);
        if (m && CHIP_KEYS.indexOf(m[1]) >= 0) {
          clearTimeout(timer);
          input.value = '';
          var q = params();
          q.delete('q');
          if (q.getAll(m[1]).indexOf(m[2]) < 0) q.append(m[1], m[2]);
          setParams(q);
        }
      } else if (e.key === 'Escape') {
        e.stopPropagation();
        input.blur();
      }
    });
  }

  // ---- tables and the inspector -------------------------------------------

  function keyTable() { return $('[data-keys]'); }
  function rowsOf(t) { return $$('tr[data-row]', t); }
  function selectedRow(t) { return $('tr[aria-selected="true"]', t); }

  function selectRow(row, open) {
    var t = row.closest('[data-keys]');
    if (!t) return;
    rowsOf(t).forEach(function (r) { r.removeAttribute('aria-selected'); });
    row.setAttribute('aria-selected', 'true');
    t.dataset.selected = row.dataset.row;
    row.scrollIntoView({ block: 'nearest' });
    // For a page with something of its own to do with a selection:
    // `open` says the row was asked for (a click, Enter), not passed
    // over (j and k).
    row.dispatchEvent(new CustomEvent('console:row', {
      bubbles: true, detail: { open: Boolean(open) },
    }));
    if (open) openInspector(t, row);
  }

  function showTab(dock, name) {
    $$('.c-tab', dock).forEach(function (b) {
      b.setAttribute('aria-selected',
                     b.dataset.tab === name ? 'true' : 'false');
    });
    $$('[data-tabpanel]', dock).forEach(function (p) {
      p.hidden = p.dataset.tabpanel !== name;
    });
    dock.dataset.tab = name;
  }

  function fillInspector(dock, html, title) {
    var body = $('[data-inspector-body]', dock);
    body.innerHTML = html;
    var head = $('[data-inspector-title]', dock);
    var own = $('[data-title]', body);
    if (head) head.textContent = own ? own.dataset.title : (title || '');
    var want = dock.dataset.tab;
    var has = want && $('.c-tab[data-tab="' + want + '"]', body);
    var first = $('.c-tab', body);
    if (first) showTab(dock, has ? want : first.dataset.tab);
    dock.hidden = false;
  }

  function rawPanel(raw) {
    var pre = doc.createElement('pre');
    pre.className = 'c-raw';
    try {
      pre.textContent = JSON.stringify(JSON.parse(raw), null, 2);
    } catch (e) {
      pre.textContent = raw;
    }
    return '<div class="c-tabs" role="tablist"><button type="button" ' +
           'class="c-tab" role="tab" data-tab="raw">Raw</button></div>' +
           '<div class="c-tabpanel" data-tabpanel="raw">' + pre.outerHTML +
           '</div>';
  }

  function openInspector(t, row) {
    var dock = $('[data-inspector]');
    if (!dock) return;
    var title = row.dataset.title || '';
    if (t.dataset.inspectUrl) {
      var sep = t.dataset.inspectUrl.indexOf('?') < 0 ? '?' : '&';
      getText(t.dataset.inspectUrl + sep + 'id=' +
              encodeURIComponent(row.dataset.row))
        .then(function (html) { fillInspector(dock, html, title); })
        .catch(function () {
          fillInspector(dock, '<div class="c-empty" data-state="bad">' +
                              '<strong>Could not load this row.</strong>' +
                              '</div>', title);
        });
    } else if (row.dataset.raw) {
      fillInspector(dock, rawPanel(row.dataset.raw), title);
    }
  }

  function closeInspector() {
    var dock = $('[data-inspector]');
    if (!dock || dock.hidden) return false;
    dock.hidden = true;
    var t = keyTable();
    if (t) {
      rowsOf(t).forEach(function (r) { r.removeAttribute('aria-selected'); });
      delete t.dataset.selected;
    }
    return true;
  }

  function moveRow(delta) {
    var t = keyTable();
    if (!t) return;
    var rows = rowsOf(t);
    if (!rows.length) return;
    var cur = rows.indexOf(selectedRow(t));
    var next = cur < 0 ? (delta > 0 ? 0 : rows.length - 1)
                       : Math.max(0, Math.min(rows.length - 1, cur + delta));
    var dock = $('[data-inspector]');
    selectRow(rows[next], dock && !dock.hidden);
  }

  // ---- plots --------------------------------------------------------------

  var plots = [];
  var SERIES_VAR = {
    blue: '--c-blue', red: '--c-red', muted: '--c-muted',
    green: '--c-green', amber: '--c-amber', violet: '--c-violet',
  };

  // A plot's value. Under a thousand as before; from there the way the
  // user reads numbers, and short on an axis whatever they chose.
  function fmtNum(v, axis) {
    if (v === null || v === undefined || isNaN(v)) return '–';
    var f = Numbers ? Numbers.current()
                    : { style: 'compact', group: ',', bytes: 'binary' };
    var a = Math.abs(v);
    if (a >= 999.5 && Numbers) {
      return Numbers.format(Numbers.text(v), 'count', {
        style: axis ? 'compact' : f.style, group: f.group, bytes: f.bytes,
      });
    }
    var mark = Numbers ? Numbers.decimalMark(f) : '.';
    if (a >= 100 || a === Math.round(a)) return String(Math.round(v));
    return v.toFixed(a >= 10 ? 1 : 2).replace('.', mark);
  }

  function fmtAxis(v) { return fmtNum(v, true); }

  function clockOf(t) {
    var p = partsOf(new Date(t * 1000));
    return two(p.h) + ':' + two(p.mi);
  }

  // A tick of a plot that spans `span` seconds: the time of day within
  // a day and a half, the day (month-day) beyond, so that a week or a
  // year reads as dates and not as midnights.
  function tickOf(t, span) {
    if (span <= 36 * 3600) return clockOf(t);
    var p = partsOf(new Date(t * 1000));
    if (span > 400 * 86400) return p.y + '-' + two(p.mo);
    return two(p.mo) + '-' + two(p.d);
  }

  function withAlpha(color, a) {
    var m = color.match(/^#([0-9a-f]{6})$/i);
    if (!m) return color;
    var n = parseInt(m[1], 16);
    return 'rgba(' + (n >> 16) + ',' + ((n >> 8) & 255) + ',' + (n & 255) +
           ',' + a + ')';
  }

  function Plot(el) {
    this.el = el;
    this.url = el.dataset.plotUrl;
    this.area = $('.c-plot-area', el);
    this.legend = $('.c-plot-legend', el);
    this.empty = $('.c-plot-empty', el);
    this.table = $('.c-plot-table', el);
    this.height = parseInt(el.dataset.height || '190', 10);
    this.u = null;
    this.data = null;
    this.key = '';
    var self = this;
    this.timer = setInterval(function () {
      if (!doc.hidden && !(paused && el.hasAttribute('data-pausable'))) {
        self.load();
      }
    }, parseInt(el.dataset.plotMs || '2000', 10));
    if (window.ResizeObserver) {
      new ResizeObserver(function () {
        if (self.u && self.area.clientWidth > 0) {
          self.u.setSize({ width: self.area.clientWidth,
                           height: self.height });
        }
      }).observe(this.area);
    }
    this.load();
  }

  Plot.prototype.load = function () {
    var self = this;
    getJson(withQuery(this.url)).then(function (j) {
      self.data = j;
      self.draw();
    }).catch(function () { /* the status bar says why */ });
  };

  Plot.prototype.rebuild = function () {
    if (this.u) { this.u.destroy(); this.u = null; }
    this.key = '';
    if (this.data) this.draw();
  };

  Plot.prototype.buildLegend = function () {
    var j = this.data;
    var self = this;
    this.legend.textContent = '';
    this.vals = [];
    j.series.forEach(function (s) {
      var item = doc.createElement('span');
      var sw = doc.createElement('span');
      sw.className = 'c-swatch';
      sw.style.background = cssVar(SERIES_VAR[s.color] || '--c-muted');
      item.appendChild(sw);
      item.appendChild(doc.createTextNode(s.label));
      var val = doc.createElement('span');
      val.className = 'c-val';
      item.appendChild(val);
      self.vals.push(val);
      self.legend.appendChild(item);
    });
    this.stats = doc.createElement('span');
    this.stats.className = 'c-plot-stats';
    this.legend.appendChild(this.stats);
  };

  Plot.prototype.summarise = function () {
    var j = this.data;
    var parts = [];
    var rows = '';
    j.series.forEach(function (s) {
      var max = null, sum = 0, n = 0, last = null;
      s.values.forEach(function (v) {
        if (v === null) return;
        if (max === null || v > max) max = v;
        sum += v; n += 1; last = v;
      });
      var avg = n ? sum / n : null;
      parts.push(s.short + ' max ' + fmtNum(max) + ' · avg ' +
                 fmtNum(avg));
      rows += '<tr><th scope="row">' + s.label + '</th><td>' +
              fmtNum(last) + '</td><td>' + fmtNum(max) + '</td><td>' +
              fmtNum(avg) + '</td></tr>';
    });
    this.stats.textContent = parts.join('  ·  ');
    if (this.table) {
      this.table.innerHTML =
        '<caption>' + (j.caption || 'Time series') + '</caption>' +
        '<thead><tr><th>series</th><th>now</th><th>max</th><th>avg</th>' +
        '</tr></thead><tbody>' + rows + '</tbody>';
    }
  };

  Plot.prototype.showValues = function (idx) {
    var j = this.data;
    var self = this;
    j.series.forEach(function (s, i) {
      var at = idx;
      if (at === null || at === undefined) {
        at = s.values.length - 1;
        while (at >= 0 && s.values[at] === null) at -= 1;
      }
      self.vals[i].textContent = at >= 0 ? fmtNum(s.values[at]) : '–';
    });
  };

  Plot.prototype.draw = function () {
    var j = this.data;
    var self = this;
    if (typeof uPlot === 'undefined' || !j || !j.series) return;
    var any = j.series.some(function (s) {
      return s.values.some(function (v) { return v !== null; });
    });
    if (this.empty) {
      this.empty.hidden = any;
      if (!any && j.empty) this.empty.textContent = j.empty;
    }
    var cols = [j.t].concat(j.series.map(function (s) { return s.values; }));
    var key = j.series.map(function (s) { return s.key; }).join(',');
    if (!this.u || key !== this.key) {
      if (this.u) this.u.destroy();
      this.key = key;
      this.buildLegend();
      var dim = cssVar('--c-dim');
      var grid = cssVar('--c-grid');
      var font = '10px "IBM Plex Mono", monospace';
      var axis = {
        stroke: dim,
        font: font,
        grid: { stroke: grid, width: 1 },
        ticks: { show: false },
      };
      this.u = new uPlot({
        width: Math.max(this.area.clientWidth, 120),
        height: this.height,
        legend: { show: false },
        cursor: { y: false, points: { size: 6 } },
        scales: {
          x: { time: true },
          y: { range: function (u, min, max) {
            return [0, max > 0 ? max * 1.1 : 1];
          } },
        },
        axes: [
          Object.assign({}, axis, {
            size: 22,
            grid: { show: false },
            // The time of day within a day; dates for longer ranges.
            values: function (u, ticks) {
              var t = self.data && self.data.t ? self.data.t : [];
              var span = t.length > 1 ? t[t.length - 1] - t[0] : 0;
              return ticks.map(function (x) { return tickOf(x, span); });
            },
          }),
          Object.assign({
            size: 42,
            values: function (u, vals) { return vals.map(fmtAxis); },
          }, axis),
        ],
        series: [{}].concat(j.series.map(function (s) {
          var c = cssVar(SERIES_VAR[s.color] || '--c-muted');
          return {
            label: s.label,
            stroke: c,
            width: 1.75,
            fill: withAlpha(c, 0.13),
            spanGaps: false,
            points: { show: false },
          };
        })),
        hooks: {
          setCursor: [function (u) { self.showValues(u.cursor.idx); }],
        },
      }, cols, this.area);
    } else {
      this.u.setData(cols);
    }
    this.summarise();
    this.showValues(this.u.cursor.idx);
  };

  function initPlots() {
    $$('[data-plot-url]').forEach(function (el) { plots.push(new Plot(el)); });
  }

  // ---- actions: POSTs that change something -----------------------------

  function csrfToken() {
    var m = doc.querySelector('meta[name="csrf-token"]');
    return m ? m.getAttribute('content') : '';
  }

  function postJson(url, body) {
    return fetch(url, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        'Accept': 'application/json',
        'X-CSRF-Token': csrfToken(),
      },
      credentials: 'same-origin',
      body: JSON.stringify(body || {}),
    }).then(function (r) {
      if (r.status === 401) { location.href = '/login'; }
      return r.text().then(function (t) {
        var j;
        try { j = JSON.parse(t); } catch (e) {
          j = { ok: r.ok, error: r.ok ? '' : (t.trim() || 'HTTP ' + r.status) };
        }
        return j;
      });
    });
  }

  function formValues(form) {
    var out = {};
    if (!form) return out;
    $$('[name]', form).forEach(function (el) {
      if ((el.type === 'checkbox' || el.type === 'radio') && !el.checked) {
        return;
      }
      out[el.name] = el.value;
    });
    return out;
  }

  // ---- dialogs ------------------------------------------------------------

  // The console asks in its own dialog, never the browser's: no
  // confirm(), prompt() or alert() anywhere. A <dialog> opened with
  // showModal() keeps focus inside it, closes on Esc and dims the page;
  // Enter submits its form, and focus goes back to what opened it.
  //
  // ask({title, text, effect, kind, ok, cancel, extra, fields}) resolves
  // to null when it is dismissed, {extra: true} for the middle button,
  // and otherwise to the fields' values by name ({} with no fields).
  //   kind    'danger' or 'immediate': how `effect` and the primary
  //           button are drawn.
  //   effect  what happens when the primary button is pressed, said
  //           plainly; required reading for anything destructive.
  //   fields  [{name, label, value, placeholder, hint, suffix,
  //             type: 'text' (default), 'textarea' or 'checkbox',
  //             options: [...] or [{value, label}] for a select,
  //             file: true (a textarea that can be filled from a file
  //             the person picks),
  //             showIf(values) -> whether the field applies now,
  //             validate(value, values) -> '' or why it is refused,
  //             normalise(value) -> the value to return}].
  //   wide    true for a dialog that holds a list or a long text.
  var dialogCount = 0;

  function make(tag, cls, text) {
    var e = doc.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    return e;
  }

  function ask(opts) {
    opts = opts || {};
    var id = 'c-dialog-' + (++dialogCount);
    var opener = doc.activeElement;
    var dlg = make('dialog', 'c-dialog');
    dlg.setAttribute('aria-labelledby', id + '-title');
    if (opts.kind) dlg.dataset.kind = opts.kind;
    if (opts.wide) dlg.dataset.wide = 'true';
    var form = make('form', 'c-dialog-form');
    form.noValidate = true;
    form.autocomplete = 'off';
    var title = make('h2', 'c-dialog-title', opts.title || 'Are you sure?');
    title.id = id + '-title';
    form.appendChild(title);
    var described = [];
    if (opts.text) {
      var text = make('p', 'c-dialog-text', opts.text);
      text.id = id + '-text';
      described.push(text.id);
      form.appendChild(text);
    }
    var inputs = [];
    (opts.fields || []).forEach(function (f, i) {
      var label = make('label', 'c-fld c-dialog-fld');
      var row = make('span', 'c-dialog-input');
      var input;
      if (f.options) {
        input = make('select');
        f.options.forEach(function (o) {
          var opt = make('option', '', typeof o === 'string' ? o : o.label);
          opt.value = typeof o === 'string' ? o : o.value;
          input.appendChild(opt);
        });
        input.value = f.value || input.options[0].value;
      } else if (f.type === 'textarea') {
        input = make('textarea');
        input.rows = f.rows || 8;
        input.value = f.value || '';
      } else {
        input = make('input');
        if (f.type === 'checkbox') {
          input.type = 'checkbox';
          input.checked = Boolean(f.value);
          label.classList.add('c-dialog-check');
        } else {
          input.value = f.value || '';
        }
      }
      input.name = f.name;
      input.id = id + '-f' + i;
      input.spellcheck = false;
      if (f.placeholder) input.placeholder = f.placeholder;
      var caption = make('span', '', f.label || f.name);
      if (f.type === 'checkbox') {
        row.appendChild(input);
        row.appendChild(caption);
      } else {
        label.appendChild(caption);
        row.appendChild(input);
      }
      if (f.suffix) row.appendChild(make('span', 'c-dialog-suffix', f.suffix));
      label.appendChild(row);
      if (f.file) {
        // The file is read here, in the page: its text goes into the
        // field, where it can be read before anything is sent.
        var pick = make('input', 'c-dialog-file');
        pick.type = 'file';
        pick.setAttribute('aria-label', 'Fill from a file');
        pick.tabIndex = -1;
        pick.addEventListener('change', function () {
          var file = pick.files && pick.files[0];
          if (!file) return;
          var reader = new FileReader();
          reader.onload = function () {
            input.value = String(reader.result);
            input.dispatchEvent(new Event('input', { bubbles: true }));
          };
          reader.readAsText(file);
        });
        var control = make('span', 'c-file');
        control.dataset.file = '';
        var choose = make('button', 'c-btn', 'Choose file');
        choose.type = 'button';
        choose.dataset.fileChoose = '';
        var shown = make('span', 'c-file-name', 'No file chosen');
        shown.dataset.fileName = '';
        shown.dataset.empty = 'true';
        control.appendChild(choose);
        control.appendChild(pick);
        control.appendChild(shown);
        label.appendChild(control);
      }
      var note = make('small', 'c-dialog-note', f.hint || '');
      note.id = id + '-n' + i;
      input.setAttribute('aria-describedby', note.id);
      label.appendChild(note);
      form.appendChild(label);
      inputs.push({ field: f, input: input, note: note, label: label });
    });
    if (opts.effect) {
      var effect = make('p', 'c-dialog-effect', opts.effect);
      effect.id = id + '-effect';
      described.push(effect.id);
      form.appendChild(effect);
    }
    if (described.length) {
      dlg.setAttribute('aria-describedby', described.join(' '));
    }
    // Every button leads with its icon: what it does, before its words.
    function lead(btn, name) {
      var NS = 'http://www.w3.org/2000/svg';
      var svg = doc.createElementNS(NS, 'svg');
      svg.setAttribute('class', 'c-ic c-ic-13');
      svg.setAttribute('aria-hidden', 'true');
      var use = doc.createElementNS(NS, 'use');
      use.setAttribute('href', '/assets/console/icons.svg#' + name);
      svg.appendChild(use);
      btn.insertBefore(svg, btn.firstChild);
    }
    var actions = make('div', 'c-dialog-actions');
    var cancel = make('button', 'c-btn', opts.cancel || 'Cancel');
    lead(cancel, 'close');
    cancel.type = 'button';
    cancel.dataset.dialog = 'cancel';
    actions.appendChild(cancel);
    var extra = null;
    if (opts.extra) {
      extra = make('button', 'c-btn', opts.extra);
      extra.type = 'button';
      extra.dataset.dialog = 'extra';
      actions.appendChild(extra);
    }
    var ok = make('button', 'c-btn c-btn-solid', opts.ok || 'Continue');
    ok.type = 'submit';
    ok.dataset.dialog = 'ok';
    lead(ok, opts.kind === 'danger' ? 'trash'
        : (opts.kind === 'immediate' ? 'bolt' : 'check'));
    actions.appendChild(ok);
    form.appendChild(actions);
    dlg.appendChild(form);

    // Says why a field is refused, under the field; true if none is.
    function valueOf(it) {
      if (it.field.type === 'checkbox') return it.input.checked ? 'true' : '';
      return it.input.value;
    }
    function current() {
      var values = {};
      inputs.forEach(function (it) { values[it.field.name] = valueOf(it); });
      return values;
    }
    // A field that does not apply is hidden and not judged.
    function applies() {
      var values = current();
      inputs.forEach(function (it) {
        it.label.hidden = Boolean(it.field.showIf) &&
                          !it.field.showIf(values);
      });
    }
    function validate(show) {
      var good = true;
      var values = current();
      inputs.forEach(function (it) {
        var why = it.field.validate && !it.label.hidden
            ? it.field.validate(valueOf(it), values) : '';
        if (why) good = false;
        if (!show && why) return;
        it.note.textContent = why || it.field.hint || '';
        it.note.dataset.state = why ? 'bad' : '';
        if (why) {
          it.input.setAttribute('aria-invalid', 'true');
        } else {
          it.input.removeAttribute('aria-invalid');
        }
      });
      return good;
    }

    return new Promise(function (resolve) {
      var result = null;
      function finish(value) {
        result = value;
        dlg.close();
      }
      inputs.forEach(function (it) {
        var again = function () {
          applies();
          // Once a field has been refused, it is judged as it is typed.
          validate(it.input.hasAttribute('aria-invalid'));
          if (opts.onInput) opts.onInput(current(), dlg);
        };
        it.input.addEventListener('input', again);
        it.input.addEventListener('change', again);
      });
      form.addEventListener('submit', function (e) {
        e.preventDefault();
        if (!validate(true)) {
          var bad = $('[aria-invalid]', form);
          if (bad) bad.focus();
          return;
        }
        var values = {};
        inputs.forEach(function (it) {
          if (it.label.hidden) { values[it.field.name] = ''; return; }
          values[it.field.name] = it.field.normalise
              ? it.field.normalise(valueOf(it)) : valueOf(it);
        });
        finish(values);
      });
      cancel.addEventListener('click', function () { finish(null); });
      if (extra) {
        extra.addEventListener('click', function () {
          finish({ extra: true });
        });
      }
      // A click on the dimmed page is a click on the dialog itself.
      dlg.addEventListener('mousedown', function (e) {
        if (e.target === dlg) finish(null);
      });
      dlg.addEventListener('close', function () {
        dlg.remove();
        if (opener && opener.focus && doc.contains(opener)) opener.focus();
        resolve(result);
      });
      (doc.querySelector('.c-app, .c-auth') || doc.body).appendChild(dlg);
      applies();
      dlg.showModal();
      if (inputs.length) {
        inputs[0].input.focus();
        if (inputs[0].input.select) inputs[0].input.select();
      } else {
        ok.focus();
      }
    });
  }

  // ---- sheets -------------------------------------------------------------

  // A sheet is a <dialog class="c-sheet"> in the page: a form that
  // comes in from the right over the content (the whole screen on a
  // phone) instead of taking a column of it. showModal() keeps the
  // focus inside it and closes it on Esc; closing gives the focus back
  // to what opened it. [data-sheet-open="<id>"] opens one,
  // [data-sheet-close] inside one closes it, and so does a click on
  // the dimmed page.
  var sheetOpeners = new WeakMap();

  function openSheet(sheet, opener) {
    if (!sheet || sheet.open) return;
    sheetOpeners.set(sheet, opener || doc.activeElement);
    if (!sheet.dataset.sheetWired) {
      sheet.dataset.sheetWired = 'true';
      sheet.addEventListener('mousedown', function (e) {
        if (e.target === sheet) sheet.close();
      });
      sheet.addEventListener('close', function () {
        var back = sheetOpeners.get(sheet);
        sheetOpeners.delete(sheet);
        if (back && back.focus && doc.contains(back)) back.focus();
        sheet.dispatchEvent(new CustomEvent('console:sheet-closed', {
          bubbles: true,
        }));
      });
    }
    sheet.showModal();
    // The first thing to fill in, not the button that closes it.
    var first = $('[data-sheet-focus]:not([hidden])', sheet) ||
                $('select, input:not([type="hidden"]), textarea', sheet);
    if (first && first.offsetParent !== null) first.focus();
  }

  function closeSheet(sheet) {
    if (sheet && sheet.open) sheet.close();
  }

  // What an element's data-confirm* attributes ask.
  function confirmOf(el) {
    return {
      title: el.dataset.confirm,
      text: el.dataset.confirmText || '',
      effect: el.dataset.confirmEffect || '',
      kind: el.dataset.confirmKind || '',
      ok: el.dataset.confirmOk || 'Continue',
    };
  }

  function runPost(el) {
    if (el.dataset.confirm) {
      ask(confirmOf(el)).then(function (yes) { if (yes) doPost(el); });
      return;
    }
    doPost(el);
  }

  function doPost(el) {
    var form = el.tagName === 'FORM' ? el : el.closest('form');
    var body = formValues(form);
    if (el.dataset.body) {
      try { Object.assign(body, JSON.parse(el.dataset.body)); } catch (e) {
        /* a body that is not JSON adds nothing */
      }
    }
    var scope = el.closest('[data-post-scope]') || form || doc;
    var errorBox = $('[data-error]', scope) || $('[data-error]');
    if (errorBox) errorBox.hidden = true;
    // A typed field that refuses its value says so where it stands
    // (widgets.js), and nothing is sent. A button that removes or
    // discards sends no field of the form and is not held by them.
    var fields = form || (scope !== doc ? scope : null);
    if (fields && window.ConsoleWidgets && !el.dataset.confirm &&
        !el.hasAttribute('data-w-skip') &&
        !window.ConsoleWidgets.check(fields)) {
      return;
    }
    el.disabled = true;
    function refused(text) {
      el.disabled = false;
      if (errorBox) {
        errorBox.textContent = text;
        errorBox.hidden = false;
        errorBox.scrollIntoView({ block: 'nearest' });
      } else {
        ask({ title: 'It did not work', text: text, ok: 'Close',
              cancel: 'Dismiss' });
      }
    }
    postJson(el.dataset.post, body).then(function (j) {
      if (j.ok) {
        el.disabled = false;
        doc.dispatchEvent(new CustomEvent('console:posted', {
          detail: { el: el, reply: j },
        }));
        if (el.hasAttribute('data-stay')) return;
        if (j.next) { location.href = j.next; } else { location.reload(); }
        return;
      }
      refused(j.error || 'It did not work, and the box did not say why.');
    }).catch(function () {
      refused('The dashboard did not answer.');
    });
  }

  // HTMX asks through the same dialog: hx-confirm raises htmx:confirm
  // before it would call the browser's own.
  doc.addEventListener('htmx:confirm', function (e) {
    if (!e.detail || !e.detail.question) return;
    e.preventDefault();
    var el = e.detail.elt;
    var opts = el ? confirmOf(el) : {};
    opts.title = e.detail.question;
    ask(opts).then(function (yes) {
      if (yes) e.detail.issueRequest(true);
    });
  });

  // ---- tips and popovers ---------------------------------------------------

  // A button that is only an icon says what it is: its aria-label,
  // and its shortcut (data-keys), beside it while the pointer is over
  // it or the focus is on it. The console's own, not the browser's
  // `title`: that one never shows for a keyboard.
  var tip = null;
  var tipFor = null;

  function tipTarget(node) {
    var el = node && node.closest ? node.closest('[data-tip], [data-n]')
                                  : null;
    if (el && el.matches('[data-n]') && !el.matches('[data-tip]')) {
      // A number written whole has nothing to add.
      return Numbers && Numbers.isNumber(el.dataset.n) &&
             numberExact(el) !== el.textContent ? el : null;
    }
    return el && !el.disabled ? el : null;
  }

  function showTip(el) {
    var text = el.dataset.tip || el.getAttribute('aria-label') || '';
    if (el.matches('[data-n]') && Numbers) text = numberExact(el);
    if (!text) return;
    if (!tip) {
      tip = make('div', 'c-tip');
      tip.setAttribute('role', 'tooltip');
      tip.id = 'c-tip';
      tip.hidden = true;
      (doc.querySelector('.c-app, .c-auth') || doc.body).appendChild(tip);
    }
    // Inside an open dialog the tip must be in the dialog's layer.
    var host = el.closest('dialog[open]') ||
               doc.querySelector('.c-app, .c-auth') || doc.body;
    if (tip.parentNode !== host) host.appendChild(tip);
    tip.textContent = '';
    tip.appendChild(make('span', '', text));
    if (el.dataset.keys) tip.appendChild(make('kbd', '', el.dataset.keys));
    tip.hidden = false;
    tipFor = el;
    var r = el.getBoundingClientRect();
    var t = tip.getBoundingClientRect();
    var left = Math.max(8, Math.min(r.left + r.width / 2 - t.width / 2,
                                    window.innerWidth - t.width - 8));
    var top = r.bottom + 6;
    if (top + t.height > window.innerHeight - 8) top = r.top - t.height - 6;
    tip.style.left = left + 'px';
    tip.style.top = top + 'px';
  }

  function hideTip() {
    if (tip) tip.hidden = true;
    tipFor = null;
  }

  function initTips() {
    doc.addEventListener('mouseover', function (e) {
      var el = tipTarget(e.target);
      if (el && el !== tipFor) showTip(el);
      if (!el && tipFor && !tipFor.matches(':focus-visible')) hideTip();
    });
    doc.addEventListener('focusin', function (e) {
      var el = tipTarget(e.target);
      if (el && el.matches(':focus-visible')) { showTip(el); } else {
        hideTip();
      }
    });
    doc.addEventListener('focusout', hideTip);
    doc.addEventListener('mousedown', hideTip, true);
    // A long press on a number, where there is no pointer to hover.
    var press = null;
    doc.addEventListener('pointerdown', function (e) {
      clearTimeout(press);
      if (e.pointerType === 'mouse') return;
      var el = tipTarget(e.target);
      if (!el || !el.matches('[data-n]')) { hideTip(); return; }
      press = setTimeout(function () { showTip(el); }, 450);
    }, true);
    ['pointerup', 'pointercancel', 'pointermove'].forEach(function (t) {
      doc.addEventListener(t, function (e) {
        if (t !== 'pointermove' || Math.abs(e.movementX) +
            Math.abs(e.movementY) > 6) {
          clearTimeout(press);
        }
      }, true);
    });
    doc.addEventListener('scroll', hideTip, true);
    doc.addEventListener('keydown', function (e) {
      if (e.key === 'Escape') hideTip();
    }, true);
  }

  // What is behind an "i": <button class="c-info" popovertarget="id">
  // and <div class="c-pop" id="id" popover>. The browser opens and
  // closes it (a click, Enter, Space; Esc, a click elsewhere); this
  // puts it under its button and says on the button that it is open.
  function initPopovers() {
    doc.addEventListener('toggle', function (e) {
      var pop = e.target;
      if (!pop.classList || !pop.classList.contains('c-pop')) return;
      var btn = $('[popovertarget="' + CSS.escape(pop.id) + '"]');
      var open = e.newState === 'open';
      if (btn) btn.setAttribute('aria-expanded', open ? 'true' : 'false');
      if (!open || !btn) return;
      var r = btn.getBoundingClientRect();
      var p = pop.getBoundingClientRect();
      var left = Math.max(
          8, Math.min(r.left, window.innerWidth - p.width - 8));
      var top = r.bottom + 6;
      if (top + p.height > window.innerHeight - 8) {
        top = Math.max(8, r.top - p.height - 6);
      }
      pop.style.left = left + 'px';
      pop.style.top = top + 'px';
    }, true);
  }

  // A banner says its first line, and "more" opens the rest: a
  // warning stays where it is seen without being a paragraph. Which
  // banners are open survives the page area being re-fetched.
  var openBanners = {};

  function clampBanner(box) {
    var text = $('.c-banner-text', box);
    if (!text) {
      text = make('span', 'c-banner-text');
      while (box.firstChild) text.appendChild(box.firstChild);
      box.appendChild(text);
    }
    var key = box.id || text.textContent.slice(0, 40);
    var btn = $('.c-info-more', box);
    if (!openBanners[key]) box.dataset.clamped = 'true';
    var cut = text.scrollWidth > text.clientWidth + 1;
    if (!cut && !openBanners[key]) {
      // It fits: there is nothing more to open.
      delete box.dataset.clamped;
      if (btn) btn.remove();
      return;
    }
    if (btn) return;
    btn = make('button', 'c-info c-info-more', openBanners[key] ? 'less'
                                                               : 'more');
    btn.type = 'button';
    btn.setAttribute('aria-expanded', openBanners[key] ? 'true' : 'false');
    btn.addEventListener('click', function () {
      openBanners[key] = !openBanners[key];
      if (openBanners[key]) { delete box.dataset.clamped; } else {
        box.dataset.clamped = 'true';
      }
      btn.textContent = openBanners[key] ? 'less' : 'more';
      btn.setAttribute('aria-expanded', openBanners[key] ? 'true' : 'false');
    });
    box.appendChild(btn);
  }

  // ---- the file control ----------------------------------------------

  function fileNamed(control) {
    var input = $('input[type="file"]', control);
    var name = $('[data-file-name]', control);
    if (!input || !name) return;
    var file = input.files && input.files[0];
    name.textContent = file ? file.name
        : (name.dataset.none || 'No file chosen');
    name.dataset.empty = file ? 'false' : 'true';
  }

  function initFiles() {
    doc.addEventListener('click', function (e) {
      var choose = e.target.closest('[data-file-choose]');
      if (!choose) return;
      var control = choose.closest('[data-file]');
      var input = control && $('input[type="file"]', control);
      if (!input) return;
      e.preventDefault();
      input.click();
    });
    doc.addEventListener('change', function (e) {
      if (!e.target.matches || !e.target.matches('input[type="file"]')) {
        return;
      }
      var control = e.target.closest('[data-file]');
      if (control) fileNamed(control);
    });
    ['dragenter', 'dragover'].forEach(function (kind) {
      doc.addEventListener(kind, function (e) {
        var control = e.target.closest && e.target.closest('[data-file]');
        if (!control) return;
        e.preventDefault();
        control.dataset.over = 'true';
      });
    });
    ['dragleave', 'drop'].forEach(function (kind) {
      doc.addEventListener(kind, function (e) {
        var control = e.target.closest && e.target.closest('[data-file]');
        if (!control) return;
        control.dataset.over = 'false';
        if (kind !== 'drop') return;
        e.preventDefault();
        var input = $('input[type="file"]', control);
        var files = e.dataTransfer && e.dataTransfer.files;
        if (!input || !files || !files.length) return;
        input.files = files;
        input.dispatchEvent(new Event('change', { bubbles: true }));
      });
    });
    $$('[data-file]').forEach(fileNamed);
  }

  function initBanners() {
    var page = $('.c-main');
    if (!page) return;
    var again = null;
    function all() { $$('.c-banner-box', page).forEach(clampBanner); }
    all();
    new MutationObserver(function () {
      clearTimeout(again);
      again = setTimeout(all, 50);
    }).observe(page, { childList: true, subtree: true });
    window.addEventListener('resize', all);
  }

  // ---- keyboard -----------------------------------------------------------

  var gAt = 0;

  function typing(e) {
    var t = e.target;
    return t && (t.tagName === 'INPUT' || t.tagName === 'TEXTAREA' ||
                 t.tagName === 'SELECT' || t.isContentEditable);
  }

  function onKey(e) {
    // While the console asks something, the keys are the dialog's:
    // Enter is its primary button, not "open the selected row".
    if (doc.querySelector('dialog[open]')) return;
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'k') {
      e.preventDefault();
      if (cmd.input) cmd.input.focus();
      return;
    }
    if (e.ctrlKey || e.metaKey || e.altKey) return;
    if (e.key === 'Escape') {
      var open = $$('.c-menu').some(function (m) { return !m.hidden; });
      if (open) { closeMenus(); return; }
      if (typing(e)) { e.target.blur(); return; }
      closeInspector();
      return;
    }
    if (typing(e)) return;
    var now = Date.now();
    if (gAt && now - gAt < 1500) {
      gAt = 0;
      var to = $('[data-key="' + CSS.escape(e.key.toLowerCase()) + '"]');
      if (to) { e.preventDefault(); location.href = to.getAttribute('href'); }
      return;
    }
    if (e.key === 'g') { gAt = now; return; }
    if (e.key === '/') {
      e.preventDefault();
      var f = $('[data-filter]');
      (f || cmd.input).focus();
      return;
    }
    if (e.key === 'j' || e.key === 'ArrowDown') {
      if (keyTable()) { e.preventDefault(); moveRow(1); }
    } else if (e.key === 'k' || e.key === 'ArrowUp') {
      if (keyTable()) { e.preventDefault(); moveRow(-1); }
    } else if (e.key === 'Enter') {
      var t = keyTable();
      var row = t && selectedRow(t);
      if (row) { e.preventDefault(); selectRow(row, true); }
    } else if (e.key === ' ' && $('[data-pause]')) {
      e.preventDefault();
      setPaused(!paused);
    }
  }

  function onClick(e) {
    var t = e.target;
    var toggle = t.closest('[data-menu]');
    if (toggle) {
      var menu = doc.getElementById(toggle.dataset.menu);
      var show = menu.hidden;
      closeMenus();
      menu.hidden = !show;
      toggle.setAttribute('aria-expanded', show ? 'true' : 'false');
      return;
    }
    if (!t.closest('.c-menu') && !t.closest('.c-cmd')) closeMenus();
    var poster = t.closest('button[data-post]');
    if (poster) {
      e.preventDefault();
      runPost(poster);
      return;
    }
    if (t.closest('[data-theme-toggle]')) {
      toggleTheme();
      return;
    }
    var choice = t.closest('[data-choice] button[data-value]');
    if (choice) { choose(choice); return; }
    var segBtn = t.closest('[data-seg] button');
    if (segBtn) {
      var q = params();
      q.set(segBtn.closest('[data-seg]').dataset.seg, segBtn.dataset.value);
      setParams(q);
      return;
    }
    if (t.closest('[data-pause]')) { setPaused(!paused); return; }
    var chip = t.closest('[data-add-chip]');
    if (chip) {
      var kv = chip.dataset.addChip.split('=');
      addChip(kv[0], kv.slice(1).join('='));
      return;
    }
    var tab = t.closest('.c-tab');
    if (tab) {
      showTab(tab.closest('[data-inspector]') || doc, tab.dataset.tab);
      return;
    }
    if (t.closest('[data-inspector-close]')) { closeInspector(); return; }
    var sheetOpen = t.closest('[data-sheet-open]');
    if (sheetOpen) {
      openSheet(doc.getElementById(sheetOpen.dataset.sheetOpen), sheetOpen);
      return;
    }
    var sheetClose = t.closest('[data-sheet-close]');
    if (sheetClose) { closeSheet(sheetClose.closest('dialog')); return; }
    var row = t.closest('tr[data-row]');
    if (!row || !row.closest('[data-keys]')) return;
    // A control that says so keeps its click to itself, and text
    // being marked in a row is not a click on the row.
    if (t.closest('[data-own-click]')) return;
    var marked = window.getSelection ? window.getSelection() : null;
    if (marked && !marked.isCollapsed && marked.containsNode(row, true)) {
      return;
    }
    selectRow(row, true);
  }

  function init() {
    setTheme(prefs && prefs.theme ||
             (root.dataset.theme === 'light' ? 'light' : 'dark'));
    if (systemLight && systemLight.addEventListener) {
      systemLight.addEventListener('change', function () {
        if (prefs && prefs.theme === 'system') setTheme('system');
      });
    }
    carryOverTheme();
    initTimes();
    initNumbers();
    initNumberCopy();
    initCmd();
    initFilter();
    renderChips();
    syncControls();
    initLive();
    initClock();
    initCountdowns();
    initPolls();
    initPlots();
    initTips();
    initPopovers();
    initBanners();
    initFiles();
    doc.addEventListener('keydown', onKey);
    doc.addEventListener('click', onClick);
    doc.addEventListener('submit', function (e) {
      if (e.target.matches('form[data-post]')) {
        e.preventDefault();
        runPost(e.target);
      }
    });
    // For a page's own script: the same POST, and the theme's colours.
    window.Console = { postJson: postJson, cssVar: cssVar, ask: ask,
                       openSheet: openSheet, closeSheet: closeSheet,
                       prefs: prefs, setPref: setPref,
                       formatTime: formatTime, renderTimes: renderTimes,
                       renderNumbers: renderNumbers };
    // For the end-to-end test: the page finished wiring itself up.
    root.dataset.consoleReady = 'true';
  }

  if (doc.readyState === 'loading') {
    doc.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
