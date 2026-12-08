// select.js: choosing one thing out of hundreds, in the console layout.
//
// A box with 48 ports, 30 zones and a few hundred VLAN sub-interfaces
// cannot offer them as a row of tabs or a native <select>. What the
// markup asks for, by attribute:
//
//   [data-picker]            a searchable combobox. data-options holds
//                            [{value, label, sub, keys, state, note,
//                            note_state, note_title, count, group}];
//                            it filters on every word typed (label,
//                            sub and keys: a description, an address,
//                            a VLAN id), is driven from the keyboard,
//                            shows a state dot, a note (a rate, say)
//                            and a count, and lists what was chosen
//                            last first.
//                            The choice goes into its hidden input
//                            (a `change` event) and, with data-go, to
//                            that URL with {value} filled in.
//   [data-rows]              a list of rows (a table body or any
//                            container of [data-item]) that can be
//                            long: data-rows-filter names its filter
//                            input, th[data-sort] sorts by a column,
//                            data-page-size pages it, rows with
//                            data-parent are grouped under the row
//                            they name and start collapsed, and
//                            input[data-pick] in a row selects it,
//                            shift-click selecting the range between.
//                            With data-rows-keep="<name>" the column
//                            it is sorted by survives the list being
//                            re-fetched (a [data-poll] region).
//   [data-rows-range]        a field that selects by name: "eth1-eth24,
//                            eth30, vlan*".
//
// It is window.Select for a page's own script: Select.rows(el) is the
// list's controller (selected(), select(names), clear()).
(function () {
  'use strict';

  var doc = document;

  function $(sel, el) { return (el || doc).querySelector(sel); }
  function $$(sel, el) {
    return Array.prototype.slice.call((el || doc).querySelectorAll(sel));
  }
  function make(tag, cls, text) {
    var e = doc.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    return e;
  }
  function parse(text, fallback) {
    try { return JSON.parse(text); } catch (e) { return fallback; }
  }
  function words(text) {
    return String(text || '').toLowerCase().split(/\s+/).filter(Boolean);
  }
  // True when every word typed is somewhere in the haystack.
  function matches(hay, needles) {
    for (var i = 0; i < needles.length; i++) {
      if (hay.indexOf(needles[i]) < 0) return false;
    }
    return true;
  }

  // ---- the picker ---------------------------------------------------------

  // How many options the list draws at once. The rest are one more
  // typed letter away, and the list says how many there are.
  var SHOWN = 120;
  var RECENT = 5;
  var pickerCount = 0;
  var openPicker = null;

  function recentOf(key) {
    if (!key) return [];
    try {
      var got = parse(localStorage.getItem('einheit:picker:' + key), []);
      return Array.isArray(got) ? got : [];
    } catch (e) { return []; }
  }
  function remember(key, value) {
    if (!key) return;
    try {
      var list = recentOf(key).filter(function (v) { return v !== value; });
      list.unshift(value);
      localStorage.setItem('einheit:picker:' + key,
                           JSON.stringify(list.slice(0, RECENT)));
    } catch (e) { /* private mode: no memory of the last choice */ }
  }

  function Picker(el) {
    var self = this;
    this.el = el;
    this.id = 'c-picker-' + (++pickerCount);
    this.key = el.dataset.pickerKey || '';
    this.options = parse(el.dataset.options, []).map(function (o) {
      if (typeof o === 'string') o = { value: o, label: o };
      o.label = o.label || o.value;
      o.hay = [o.label, o.value, o.sub || '', o.keys || '', o.group || '']
          .join(' ').toLowerCase();
      return o;
    });
    this.input = $('input[type="hidden"]', el);
    this.button = $('.c-picker-btn', el);
    this.valueEl = $('.c-picker-value', el);
    this.placeholder = el.dataset.placeholder || 'choose';
    this.shown = [];
    this.active = -1;
    this.pop = null;
    this.button.setAttribute('aria-haspopup', 'listbox');
    this.button.setAttribute('aria-expanded', 'false');
    this.button.addEventListener('click', function () {
      if (self.pop) { self.close(true); } else { self.open(); }
    });
    this.button.addEventListener('keydown', function (e) {
      if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
        e.preventDefault();
        e.stopPropagation();
        self.open();
      }
    });
    this.show();
    el.dataset.pickerReady = 'true';
  }

  Picker.prototype.optionOf = function (value) {
    for (var i = 0; i < this.options.length; i++) {
      if (this.options[i].value === value) return this.options[i];
    }
    return null;
  };

  // The button says what is chosen.
  Picker.prototype.show = function () {
    var o = this.optionOf(this.input ? this.input.value : '');
    this.valueEl.textContent = o ? o.label : this.placeholder;
    this.valueEl.dataset.empty = o ? 'false' : 'true';
  };

  Picker.prototype.open = function () {
    if (openPicker && openPicker !== this) openPicker.close(false);
    var self = this;
    var pop = make('div', 'c-picker-pop');
    pop.id = this.id + '-pop';
    var search = make('input', 'c-picker-search');
    search.type = 'text';
    search.spellcheck = false;
    search.autocomplete = 'off';
    search.placeholder = this.el.dataset.searchPlaceholder ||
                         'type to filter';
    search.setAttribute('role', 'combobox');
    search.setAttribute('aria-expanded', 'true');
    search.setAttribute('aria-autocomplete', 'list');
    search.setAttribute('aria-controls', this.id + '-list');
    search.setAttribute('aria-label',
                        this.el.dataset.label || this.placeholder);
    var list = make('div', 'c-picker-list');
    list.id = this.id + '-list';
    list.setAttribute('role', 'listbox');
    var count = make('div', 'c-picker-count');
    count.setAttribute('aria-live', 'polite');
    pop.appendChild(search);
    pop.appendChild(list);
    pop.appendChild(count);
    // Inside a dialog the list belongs to the dialog: anything outside
    // it is under the dialog's backdrop.
    (this.el.closest('dialog') || $('.c-app') || doc.body).appendChild(pop);
    this.pop = pop;
    this.search = search;
    this.list = list;
    this.count = count;
    this.button.setAttribute('aria-expanded', 'true');
    openPicker = this;
    this.place();
    this.render('');
    search.focus();
    search.addEventListener('input', function () {
      self.render(search.value);
    });
    search.addEventListener('keydown', function (e) { self.onKey(e); });
    list.addEventListener('mousedown', function (e) {
      // The search field keeps the focus while the mouse chooses.
      e.preventDefault();
    });
    list.addEventListener('click', function (e) {
      var opt = e.target.closest('[role="option"]');
      if (opt) self.choose(self.shown[parseInt(opt.dataset.index, 10)]);
    });
  };

  // Under the button, or above it where there is no room below; never
  // wider than the window. Fixed, so no panel clips it.
  Picker.prototype.place = function () {
    var r = this.button.getBoundingClientRect();
    var vw = window.innerWidth, vh = window.innerHeight;
    var width = Math.min(Math.max(r.width, 420), vw - 16);
    var left = Math.max(8, Math.min(r.left, vw - width - 8));
    var below = vh - r.bottom - 12;
    var above = r.top - 12;
    var height = Math.min(380, Math.max(below, above));
    this.pop.style.width = width + 'px';
    this.pop.style.left = left + 'px';
    this.pop.style.maxHeight = Math.max(140, height) + 'px';
    if (below >= 200 || below >= above) {
      this.pop.style.top = (r.bottom + 4) + 'px';
      this.pop.style.bottom = 'auto';
    } else {
      this.pop.style.top = 'auto';
      this.pop.style.bottom = (vh - r.top + 4) + 'px';
    }
  };

  Picker.prototype.render = function (text) {
    var self = this;
    var needles = words(text);
    var all = this.options.filter(function (o) {
      return matches(o.hay, needles);
    });
    var rows = [];
    // With nothing typed, what was chosen last comes first.
    if (!needles.length) {
      recentOf(this.key).forEach(function (v) {
        var o = self.optionOf(v);
        if (o) rows.push({ o: o, group: 'Recent' });
      });
    }
    var recent = rows.length;
    all.slice(0, SHOWN).forEach(function (o) {
      rows.push({ o: o, group: o.group || '' });
    });
    this.list.textContent = '';
    this.shown = rows.map(function (r) { return r.o; });
    var group = null;
    rows.forEach(function (r, i) {
      var g = r.group || (recent ? 'All' : '');
      if (g !== group) {
        group = g;
        if (g) {
          var head = make('div', 'c-picker-group', g);
          head.setAttribute('role', 'presentation');
          self.list.appendChild(head);
        }
      }
      var o = r.o;
      var opt = make('div', 'c-picker-opt');
      opt.id = self.id + '-o' + i;
      opt.dataset.index = i;
      opt.dataset.value = o.value;
      opt.setAttribute('role', 'option');
      opt.setAttribute('aria-selected', 'false');
      if (self.input && o.value === self.input.value) {
        opt.dataset.current = 'true';
      }
      if (o.state) {
        var dot = make('span', 'c-dot');
        dot.dataset.state = o.state;
        if (o.state_title) dot.title = o.state_title;
        opt.appendChild(dot);
      }
      opt.appendChild(make('span', 'c-picker-name', o.label));
      if (o.sub) {
        var sub = make('span', 'c-picker-sub', o.sub);
        // What is shortened here is whole in the tip.
        if (o.keys) sub.title = o.keys;
        opt.appendChild(sub);
      }
      if (o.note) {
        var note = make('span', 'c-picker-note', o.note);
        if (o.note_state) note.dataset.state = o.note_state;
        if (o.note_title) note.title = o.note_title;
        opt.appendChild(note);
      }
      if (o.count !== undefined && o.count !== '') {
        opt.appendChild(make('span', 'c-picker-n', String(o.count)));
      }
      self.list.appendChild(opt);
    });
    if (!all.length) {
      this.list.appendChild(make('div', 'c-picker-none',
                                 'Nothing matches "' + text + '".'));
    }
    this.count.textContent = all.length > SHOWN
        ? SHOWN + ' of ' + all.length + ' shown: type more to narrow'
        : all.length + ' of ' + this.options.length;
    // Start on the current choice when it is listed, else the first.
    var start = recent && !needles.length ? 0 : -1;
    if (start < 0) {
      for (var i = 0; i < this.shown.length; i++) {
        if (this.input && this.shown[i].value === this.input.value) {
          start = i;
          break;
        }
      }
    }
    this.setActive(this.shown.length ? Math.max(0, start) : -1);
  };

  Picker.prototype.setActive = function (i) {
    var old = $('[aria-selected="true"]', this.list);
    if (old) old.setAttribute('aria-selected', 'false');
    this.active = i;
    if (i < 0) {
      this.search.removeAttribute('aria-activedescendant');
      return;
    }
    var opt = doc.getElementById(this.id + '-o' + i);
    if (!opt) return;
    opt.setAttribute('aria-selected', 'true');
    this.search.setAttribute('aria-activedescendant', opt.id);
    opt.scrollIntoView({ block: 'nearest' });
  };

  Picker.prototype.onKey = function (e) {
    var n = this.shown.length;
    var step = { ArrowDown: 1, ArrowUp: -1, PageDown: 8, PageUp: -8 }[e.key];
    if (step) {
      e.preventDefault();
      e.stopPropagation();
      if (n) this.setActive(Math.max(0, Math.min(n - 1, this.active + step)));
      return;
    }
    if (e.key === 'Home' || e.key === 'End') {
      // With text typed these are the text's own keys.
      if (this.search.value) return;
      e.preventDefault();
      if (n) this.setActive(e.key === 'Home' ? 0 : n - 1);
      return;
    }
    if (e.key === 'Enter') {
      e.preventDefault();
      e.stopPropagation();
      if (this.active >= 0) this.choose(this.shown[this.active]);
      return;
    }
    if (e.key === 'Escape') {
      e.preventDefault();
      e.stopPropagation();
      this.close(true);
      return;
    }
    if (e.key === 'Tab') this.close(false);
  };

  Picker.prototype.close = function (refocus) {
    if (!this.pop) return;
    this.pop.remove();
    this.pop = null;
    this.button.setAttribute('aria-expanded', 'false');
    if (openPicker === this) openPicker = null;
    if (refocus) this.button.focus();
  };

  Picker.prototype.choose = function (o) {
    if (!o) return;
    remember(this.key, o.value);
    if (this.input) this.input.value = o.value;
    this.show();
    this.close(true);
    if (this.input) {
      this.input.dispatchEvent(new Event('change', { bubbles: true }));
    }
    this.el.dispatchEvent(new CustomEvent('console:pick', {
      bubbles: true, detail: { value: o.value, option: o },
    }));
    if (this.el.dataset.go) {
      location.href = this.el.dataset.go.replace(
          '{value}', encodeURIComponent(o.value));
    }
  };

  // Set the choice from a script.
  Picker.prototype.set = function (value) {
    if (this.input) this.input.value = value;
    this.show();
  };

  function picker(el) {
    if (!el.cPicker) el.cPicker = new Picker(el);
    return el.cPicker;
  }

  // ---- long lists: filter, sort, page, group, select ---------------------

  // "eth1-eth24, eth30, vlan*" against the names there are. Returns
  // {names: [...], unknown: [...]}.
  function expandRange(text, names) {
    var out = [], unknown = [], seen = {};
    function add(n) {
      if (!seen[n]) { seen[n] = true; out.push(n); }
    }
    String(text || '').split(/[\s,]+/).filter(Boolean).forEach(function (t) {
      var found = false;
      var m = t.match(/^(.*?)(\d+)-(?:(.*?))?(\d+)$/);
      if (m && (m[3] === undefined || m[3] === '' || m[3] === m[1])) {
        var lo = parseInt(m[2], 10), hi = parseInt(m[4], 10);
        if (lo > hi) { var x = lo; lo = hi; hi = x; }
        names.forEach(function (n) {
          if (n.length <= m[1].length ||
              n.slice(0, m[1].length) !== m[1]) {
            return;
          }
          var rest = n.slice(m[1].length);
          if (!/^\d+$/.test(rest)) return;
          var v = parseInt(rest, 10);
          if (v >= lo && v <= hi) { add(n); found = true; }
        });
      } else if (t.indexOf('*') >= 0) {
        var re = new RegExp('^' + t.split('*').map(function (p) {
          return p.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
        }).join('.*') + '$');
        names.forEach(function (n) {
          if (re.test(n)) { add(n); found = true; }
        });
      } else if (names.indexOf(t) >= 0) {
        add(t);
        found = true;
      }
      if (!found) unknown.push(t);
    });
    return { names: out, unknown: unknown };
  }

  // A number as a cell shows it: "1.2k", "3 M", "12", "–".
  function numberOf(text) {
    var m = String(text).replace(/,/g, '').match(/-?\d+(\.\d+)?/);
    if (!m) return -Infinity;
    var v = parseFloat(m[0]);
    var unit = String(text).slice(m.index + m[0].length).trim().charAt(0);
    var scale = { k: 1e3, K: 1e3, M: 1e6, G: 1e9, T: 1e12 }[unit];
    return scale ? v * scale : v;
  }

  // Names with numbers in them in the order a person counts: eth2
  // before eth10.
  function natural(a, b) {
    return a.localeCompare(b, undefined, { numeric: true,
                                           sensitivity: 'base' });
  }

  // The sort of a list that is re-fetched, by its data-rows-keep name.
  var kept = {};

  function Rows(el) {
    var self = this;
    this.el = el;
    this.keep = el.dataset.rowsKeep || '';
    this.body = el.tagName === 'TABLE' ? (el.tBodies[0] || el) : el;
    this.items = $$('tr[data-row], [data-item]', this.body);
    this.items.forEach(function (it, i) {
      it.cOrder = i;
      it.cHay = (it.textContent + ' ' + (it.dataset.search || ''))
          .toLowerCase();
    });
    this.pageSize = parseInt(el.dataset.pageSize || '0', 10);
    this.page = 0;
    this.sort = null;
    this.needles = [];
    this.open = {};
    this.anchor = null;
    this.filterInput = el.dataset.rowsFilter
        ? $(el.dataset.rowsFilter) : null;
    this.countEl = el.dataset.rowsCount ? $(el.dataset.rowsCount) : null;
    this.pager = el.dataset.rowsPager ? $(el.dataset.rowsPager) : null;
    this.selectedEl = el.dataset.rowsSelected
        ? $(el.dataset.rowsSelected) : null;
    if (this.filterInput) {
      var timer = null;
      this.filterInput.addEventListener('input', function () {
        clearTimeout(timer);
        timer = setTimeout(function () {
          self.needles = words(self.filterInput.value);
          self.page = 0;
          self.apply();
        }, 80);
      });
      this.filterInput.addEventListener('keydown', function (e) {
        if (e.key === 'Escape' && self.filterInput.value) {
          e.stopPropagation();
          self.filterInput.value = '';
          self.needles = [];
          self.page = 0;
          self.apply();
        }
      });
      this.needles = words(this.filterInput.value);
    }
    $$('th[data-sort]', el).forEach(function (th) {
      var b = make('button', 'c-th-sort');
      b.type = 'button';
      while (th.firstChild) b.appendChild(th.firstChild);
      th.appendChild(b);
      th.setAttribute('aria-sort', 'none');
      b.addEventListener('click', function () { self.sortBy(th); });
    });
    el.addEventListener('click', function (e) { self.onClick(e); });
    var was = this.keep ? kept[this.keep] : null;
    if (was) {
      var head = $$('th', el)[was.col];
      if (head && head.dataset.sort) {
        this.sort = was;
        head.setAttribute('aria-sort',
                          was.dir === 1 ? 'ascending' : 'descending');
      }
    }
    if (this.pager) {
      this.pager.addEventListener('click', function (e) {
        var b = e.target.closest('[data-page]');
        if (!b) return;
        self.page += b.dataset.page === 'next' ? 1 : -1;
        self.apply();
        var scroller = self.el.closest('.c-scroll');
        if (scroller) scroller.scrollTop = 0;
      });
    }
    this.apply();
    el.dataset.rowsReady = 'true';
  }

  Rows.prototype.sortBy = function (th) {
    var col = th.cellIndex;
    var kind = th.dataset.sort;
    // none -> ascending -> descending -> the order it came in.
    var dir = !this.sort || this.sort.col !== col ? 1
        : (this.sort.dir === 1 ? -1 : 0);
    $$('th[data-sort]', this.el).forEach(function (o) {
      o.setAttribute('aria-sort', 'none');
    });
    this.sort = dir ? { col: col, dir: dir, kind: kind } : null;
    if (dir) {
      th.setAttribute('aria-sort', dir === 1 ? 'ascending' : 'descending');
    }
    if (this.keep) kept[this.keep] = this.sort;
    this.page = 0;
    this.apply();
  };

  Rows.prototype.keyOf = function (it) {
    var cell = it.cells ? it.cells[this.sort.col] : null;
    // A number the console wrote ([data-n]) sorts by its value, not by
    // its text: 18.7k after 999, and 100.000 as a hundred thousand.
    var num = cell && !cell.dataset.sortValue
        ? cell.querySelector('[data-n]') : null;
    var text = cell ? (cell.dataset.sortValue ||
                       (num ? num.dataset.n : cell.textContent.trim()))
                    : '';
    return this.sort.kind === 'num' ? numberOf(text) : text;
  };

  // Decide which rows show, in which order, and say how many.
  Rows.prototype.apply = function () {
    var self = this;
    var filtering = this.needles.length > 0;
    var sorted = Boolean(this.sort);
    var order = this.items.slice();
    if (sorted) {
      order.sort(function (a, b) {
        var ka = self.keyOf(a), kb = self.keyOf(b);
        var c = self.sort.kind === 'num' ? ka - kb : natural(ka, kb);
        if (isNaN(c)) c = 0;
        return (c || a.cOrder - b.cOrder) * self.sort.dir;
      });
    } else {
      order.sort(function (a, b) { return a.cOrder - b.cOrder; });
    }
    // Grouped as it came, flat while it is sorted by a column.
    this.el.dataset.sorted = sorted ? 'true' : 'false';
    var hit = {};
    var childHit = {};
    order.forEach(function (it) {
      if (!filtering || matches(it.cHay, self.needles)) {
        hit[it.cOrder] = true;
        if (it.dataset.parent) childHit[it.dataset.parent] = true;
      }
    });
    var visible = [];
    order.forEach(function (it) {
      var parent = it.dataset.parent;
      var show;
      if (parent && !sorted) {
        show = hit[it.cOrder] && (filtering || self.open[parent]);
      } else {
        // A parent stays to hold the children that match.
        show = hit[it.cOrder] ||
               (!sorted && childHit[it.dataset.name || it.dataset.row]);
      }
      if (show) visible.push(it);
    });
    var total = visible.length;
    var pages = this.pageSize ? Math.max(1, Math.ceil(total /
                                                      this.pageSize)) : 1;
    this.page = Math.max(0, Math.min(pages - 1, this.page));
    var from = this.pageSize ? this.page * this.pageSize : 0;
    var to = this.pageSize ? Math.min(total, from + this.pageSize) : total;
    var shown = {};
    visible.slice(from, to).forEach(function (it) {
      shown[it.cOrder] = true;
    });
    order.forEach(function (it) {
      it.hidden = !shown[it.cOrder];
      self.body.appendChild(it);
    });
    this.visible = visible.slice(from, to);
    $$('[data-toggle-children]', this.body).forEach(function (b) {
      var name = b.dataset.toggleChildren;
      var open = Boolean(self.open[name]) || (filtering && childHit[name]);
      b.setAttribute('aria-expanded', open ? 'true' : 'false');
      b.disabled = sorted;
    });
    if (this.countEl) {
      this.countEl.textContent = filtering
          ? total + ' of ' + this.items.length + ' match'
          : this.items.length + ' in all';
    }
    if (this.pager) {
      this.pager.hidden = pages <= 1;
      var label = $('[data-page-label]', this.pager);
      if (label) {
        label.textContent = total
            ? (from + 1) + ' to ' + to + ' of ' + total : 'none';
      }
      $$('[data-page]', this.pager).forEach(function (b) {
        b.disabled = b.dataset.page === 'next' ? self.page >= pages - 1
                                               : self.page <= 0;
      });
    }
    var none = this.el.dataset.rowsNone ? $(this.el.dataset.rowsNone) : null;
    if (none) none.hidden = total > 0;
    this.sayPicked();
  };

  Rows.prototype.boxes = function () {
    return $$('input[data-pick]', this.body);
  };

  Rows.prototype.selected = function () {
    return this.boxes().filter(function (b) { return b.checked; })
        .map(function (b) { return b.value; });
  };

  Rows.prototype.sayPicked = function () {
    var picked = this.selected();
    this.items.forEach(function (it) {
      var box = $('input[data-pick]', it);
      if (box) it.dataset.picked = box.checked ? 'true' : 'false';
    });
    var all = $('input[data-pick-all]', this.el);
    if (all) {
      var vis = this.visible.map(function (it) {
        return $('input[data-pick]', it);
      }).filter(Boolean);
      var on = vis.filter(function (b) { return b.checked; }).length;
      all.checked = vis.length > 0 && on === vis.length;
      all.indeterminate = on > 0 && on < vis.length;
    }
    if (this.selectedEl) {
      this.selectedEl.textContent = picked.length + ' selected';
    }
    this.el.dispatchEvent(new CustomEvent('console:selection', {
      bubbles: true, detail: { values: picked },
    }));
  };

  Rows.prototype.select = function (names, on) {
    var want = {};
    names.forEach(function (n) { want[n] = true; });
    this.boxes().forEach(function (b) {
      if (want[b.value]) b.checked = on !== false;
    });
    this.sayPicked();
  };

  Rows.prototype.clear = function () {
    this.boxes().forEach(function (b) { b.checked = false; });
    this.anchor = null;
    this.sayPicked();
  };

  Rows.prototype.names = function () {
    return this.boxes().map(function (b) { return b.value; });
  };

  Rows.prototype.onClick = function (e) {
    var self = this;
    var toggle = e.target.closest('[data-toggle-children]');
    if (toggle) {
      e.stopPropagation();
      var name = toggle.dataset.toggleChildren;
      this.open[name] = !this.open[name];
      this.apply();
      return;
    }
    var all = e.target.closest('input[data-pick-all]');
    if (all) {
      // Every row that is shown, not the ones a filter hides.
      this.visible.forEach(function (it) {
        var b = $('input[data-pick]', it);
        if (b) b.checked = all.checked;
      });
      this.anchor = null;
      this.sayPicked();
      return;
    }
    var box = e.target.closest('input[data-pick]');
    if (!box) return;
    e.stopPropagation();
    var row = box.closest('tr[data-row], [data-item]');
    var at = this.visible.indexOf(row);
    if (e.shiftKey && this.anchor !== null && at >= 0) {
      var from = this.visible.indexOf(this.anchor);
      if (from >= 0) {
        var lo = Math.min(from, at), hi = Math.max(from, at);
        this.visible.slice(lo, hi + 1).forEach(function (it) {
          var b = $('input[data-pick]', it);
          if (b) b.checked = box.checked;
        });
      }
    }
    this.anchor = row;
    self.sayPicked();
  };

  function rows(el) {
    if (!el.cRows) el.cRows = new Rows(el);
    return el.cRows;
  }

  // The field that selects by name, for the list it points at.
  function initRange(input) {
    var list = $(input.dataset.rowsRange);
    if (!list) return;
    var note = input.dataset.note ? $(input.dataset.note) : null;
    function run() {
      var ctl = rows(list);
      var got = expandRange(input.value, ctl.names());
      ctl.select(got.names, true);
      if (note) {
        note.textContent = !input.value.trim() ? ''
            : got.names.length + ' selected' +
              (got.unknown.length
                   ? '; not on this box: ' + got.unknown.join(', ') : '');
        note.dataset.state = got.unknown.length ? 'bad' : '';
      }
      if (!got.unknown.length) input.value = '';
    }
    input.addEventListener('keydown', function (e) {
      if (e.key === 'Enter') { e.preventDefault(); run(); }
    });
    var go = input.dataset.button ? $(input.dataset.button) : null;
    if (go) go.addEventListener('click', run);
  }

  function init() {
    $$('[data-picker]').forEach(picker);
    $$('[data-rows]').forEach(rows);
    $$('input[data-rows-range]').forEach(initRange);
    doc.addEventListener('mousedown', function (e) {
      if (openPicker && !openPicker.pop.contains(e.target) &&
          !openPicker.el.contains(e.target)) {
        openPicker.close(false);
      }
    });
    // A list that was re-fetched is a new list: wire it up again.
    doc.addEventListener('console:polled', function (e) {
      $$('[data-rows]', e.target).forEach(rows);
    });
    // A list that moves under an open picker would leave it floating.
    window.addEventListener('resize', function () {
      if (openPicker) openPicker.close(false);
    });
    doc.addEventListener('scroll', function (e) {
      if (openPicker && !openPicker.pop.contains(e.target)) {
        openPicker.close(false);
      }
    }, true);
    // A picker that arrives later (a fragment loaded into the dock)
    // is wired up as it arrives.
    new MutationObserver(function (changes) {
      changes.forEach(function (c) {
        Array.prototype.forEach.call(c.addedNodes, function (n) {
          if (n.nodeType !== 1) return;
          if (n.matches('[data-picker]')) picker(n);
          $$('[data-picker]', n).forEach(picker);
        });
      });
    }).observe(doc.body, { childList: true, subtree: true });
    window.Select = { picker: picker, rows: rows, expandRange: expandRange };
    doc.documentElement.dataset.selectReady = 'true';
  }

  if (doc.readyState === 'loading') {
    doc.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();
