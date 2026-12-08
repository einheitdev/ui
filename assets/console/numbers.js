// numbers.js: how the console writes a number and reads one typed into
// a field. The browser's twin of einheit/ui/numbers.h, function for
// function; tests/number_vectors.json holds both to the same output
// (ctest runs this file under node against it). No dependency; loaded
// before console.js and widgets.js, which use it as ConsoleNumbers.
//
// A format is {style: 'grouped'|'compact', group: the separator itself,
// bytes: 'binary'|'decimal'}. A number is decimal text ("18691", "-3",
// "7.083"), so both sides round the same digits: half away from zero.
//
// On a page, an element with data-n="<decimal text>" is a number the
// console wrote: data-nk is its kind (count, rate, bytes, bits; count
// when absent). console.js writes it again when the person changes
// their choice or the element arrives in a pushed fragment, shows the
// exact value in a tip, and copies the exact value.
(function (root) {
  'use strict';

  var NARROW = ' ';
  var APOSTROPHE = '’';

  function decimalMark(f) { return f && f.group === '.' ? ',' : '.'; }

  function groupOf(choice, browserGroup) {
    if (choice === 'dot') return '.';
    if (choice === 'comma') return ',';
    if (choice === 'space') return NARROW;
    if (choice === 'none') return '';
    return browserGroup;
  }

  // {neg, m: BigInt magnitude, fd: digits after the point} or null.
  function parseDecimal(s) {
    var m = /^(-?)([0-9]{1,21})(?:\.([0-9]{1,9}))?$/.exec(String(s));
    if (!m) return null;
    var frac = m[3] || '';
    return { neg: m[1] === '-', m: BigInt(m[2] + frac), fd: frac.length };
  }

  function pow(base, n) {
    var out = 1n;
    for (var i = 0; i < n; i++) out *= BigInt(base);
    return out;
  }

  function roundDiv(n, d) { return (2n * n + d) / (2n * d); }

  function grouped(digits, sep) {
    var out = '';
    for (var i = 0; i < digits.length; i++) {
      if (i > 0 && (digits.length - i) % 3 === 0) out += sep;
      out += digits.charAt(i);
    }
    return out;
  }

  function sign(d, shown) { return d.neg && shown !== 0n ? '-' : ''; }

  function tenths(t, mark) {
    return String(t / 10n) + mark + String(t % 10n);
  }

  var SI = ['', 'k', 'M', 'G', 'T', 'P', 'E'];

  function scaled(d, mark) {
    var one = pow(10, d.fd);
    for (var k = 1; k < SI.length; k++) {
      var t = roundDiv(d.m * 10n, one * pow(1000, k));
      if (t < 10000n || k + 1 === SI.length) {
        return sign(d, t) + tenths(t, mark) + SI[k];
      }
    }
    return '';
  }

  function formatCount(d, f) {
    var whole = roundDiv(d.m, pow(10, d.fd));
    if (f.style === 'compact' && whole >= 1000n) {
      return scaled(d, decimalMark(f));
    }
    return sign(d, whole) + grouped(String(whole), f.group);
  }

  function formatRate(d, f, unit) {
    var one = pow(10, d.fd);
    if (d.m === 0n) return '0' + unit;
    var t = roundDiv(d.m * 10n, one);
    if (t < 100n) return sign(d, t) + tenths(t, decimalMark(f)) + unit;
    var whole = roundDiv(d.m, one);
    if (f.style === 'compact' && whole >= 1000n) {
      return scaled(d, decimalMark(f)) + unit;
    }
    return sign(d, whole) + grouped(String(whole), f.group) + unit;
  }

  var BINARY = ['B', 'KiB', 'MiB', 'GiB', 'TiB', 'PiB', 'EiB'];
  var DECIMAL_BYTES = ['B', 'kB', 'MB', 'GB', 'TB', 'PB', 'EB'];

  function formatBytes(d, f) {
    var binary = f.bytes !== 'decimal';
    var base = binary ? 1024 : 1000;
    var units = binary ? BINARY : DECIMAL_BYTES;
    var one = pow(10, d.fd);
    var whole = roundDiv(d.m, one);
    if (whole < BigInt(base)) return sign(d, whole) + String(whole) + ' B';
    for (var k = 1; k < units.length; k++) {
      var t = roundDiv(d.m * 10n, one * pow(base, k));
      if (t < BigInt(base * 10) || k + 1 === units.length) {
        return sign(d, t) + tenths(t, decimalMark(f)) + ' ' + units[k];
      }
    }
    return '';
  }

  var BITS = ['b/s', 'kb/s', 'Mb/s', 'Gb/s', 'Tb/s'];

  function formatBits(d, f) {
    var one = pow(10, d.fd);
    var whole = roundDiv(d.m, one);
    if (whole < 1000n) return sign(d, whole) + String(whole) + ' b/s';
    for (var k = 1; k < BITS.length; k++) {
      var scale = one * pow(1000, k);
      var t = roundDiv(d.m * 10n, scale);
      var last = k + 1 === BITS.length;
      if (t >= 10000n && !last) continue;
      if (t < 100n || k >= 3) {
        return sign(d, t) + tenths(t, decimalMark(f)) + ' ' + BITS[k];
      }
      var w = roundDiv(d.m, scale);
      if (w >= 1000n && !last) continue;
      return sign(d, w) + String(w) + ' ' + BITS[k];
    }
    return '';
  }

  // Whether text is a number these functions write (decimal text).
  function isNumber(value) { return parseDecimal(value) !== null; }

  function format(value, kind, f) {
    var d = parseDecimal(value);
    if (!d) return String(value);
    if (kind === 'rate') return formatRate(d, f, '/s');
    if (kind === 'persec') return formatRate(d, f, '');
    if (kind === 'bytes') return formatBytes(d, f);
    if (kind === 'bits') return formatBits(d, f);
    return formatCount(d, f);
  }

  function exact(value, kind, f) {
    var d = parseDecimal(value);
    if (!d) return String(value);
    var one = pow(10, d.fd);
    if (kind !== 'bytes' && kind !== 'bits') {
      var h = roundDiv(d.m * 100n, one);
      var out = sign(d, h) + grouped(String(h / 100n), f.group);
      var cents = Number(h % 100n);
      if (cents !== 0) {
        out += decimalMark(f) + Math.floor(cents / 10);
        if (cents % 10 !== 0) out += cents % 10;
      }
      return kind === 'rate' ? out + '/s' : out;
    }
    var whole = roundDiv(d.m, one);
    return sign(d, whole) + grouped(String(whole), f.group) +
           (kind === 'bytes' ? ' B' : ' b/s');
  }

  // Decimal text for a number the script has as a double: at most three
  // decimals, as the server's numbers::Text(double).
  function text(v) {
    if (typeof v !== 'number' || !isFinite(v)) return '0';
    var s = v.toFixed(3).replace(/0+$/, '').replace(/\.$/, '');
    return s === '-0' ? '0' : s;
  }

  // ---- reading what a person typed ---------------------------------------

  var WHITE = /^[\s   ]+|[\s   ]+$/g;
  var SPACE_LIKE = /^[ _'’   ]/;

  function multiplier(suffix, units, f) {
    if (suffix === '') return 1n;
    var binary = f.bytes !== 'decimal';
    var si = function (c, base) {
      var at = 'kmgt'.indexOf(c);
      return at < 0 ? 0n : pow(base, at + 1);
    };
    if (units === 'si') return suffix.length === 1 ? si(suffix, 1000) : 0n;
    if (units !== 'bytes') return 0n;
    if (suffix === 'b') return 1n;
    if (suffix.length === 1) return si(suffix, binary ? 1024 : 1000);
    if (suffix.length === 2 && suffix.charAt(1) === 'b') {
      return si(suffix.charAt(0), 1000);
    }
    if (suffix.length === 3 && suffix.slice(1) === 'ib') {
      return si(suffix.charAt(0), 1024);
    }
    return 0n;
  }

  // The whole number typed, as decimal text, or null. units: '' (digits
  // only), 'group', 'si', 'bytes'. See numbers.h, Parse.
  function parse(typed, units, f) {
    var s = String(typed === undefined || typed === null ? '' : typed)
        .replace(WHITE, '');
    if (s === '') return null;
    if (!units) {
      return /^[0-9]{1,18}$/.test(s) ? String(BigInt(s)) : null;
    }
    var lm = /[A-Za-z]*$/.exec(s);
    var suffix = lm[0].toLowerCase();
    var mult = multiplier(suffix, units, f);
    if (mult === 0n) return null;
    var number = s.slice(0, s.length - lm[0].length).replace(WHITE, '');
    if (number === '') return null;

    var runs = [''];
    var seps = [];
    for (var i = 0; i < number.length; i++) {
      var c = number.charAt(i);
      if (c >= '0' && c <= '9') {
        runs[runs.length - 1] += c;
      } else if (c === '.' || c === ',') {
        seps.push(c);
        runs.push('');
      } else if (SPACE_LIKE.test(c)) {
        seps.push('S');
        runs.push('');
      } else {
        return null;
      }
    }
    for (var r = 0; r < runs.length; r++) {
      if (runs[r] === '') return null;
    }

    var count = function (ch) {
      return seps.filter(function (x) { return x === ch; }).length;
    };
    var decimalAt = -1;
    var dots = count('.');
    var commas = count(',');
    if (seps.length) {
      var last = seps[seps.length - 1];
      var lastI = seps.length - 1;
      if (dots > 0 && commas > 0) {
        if (last === 'S' || count(last) !== 1) return null;
        decimalAt = lastI;
      } else if ((dots === 1 || commas === 1) && last !== 'S' &&
                 suffix !== '') {
        var theirs = f.group === last;
        if (!(runs[runs.length - 1].length === 3 && theirs)) {
          decimalAt = lastI;
        }
      }
    }
    if (decimalAt >= 0 && units === 'group') return null;

    var wholeRuns = decimalAt >= 0 ? decimalAt + 1 : runs.length;
    var grouping = '';
    for (var g = 0; g + 1 < wholeRuns; g++) {
      if (grouping === '') grouping = seps[g];
      if (seps[g] !== grouping) return null;
    }
    if (wholeRuns > 1) {
      if (runs[0].length > 3) return null;
      for (var w = 1; w < wholeRuns; w++) {
        if (runs[w].length !== 3) return null;
      }
    }
    var whole = runs.slice(0, wholeRuns).join('');
    var frac = decimalAt >= 0 ? runs[runs.length - 1] : '';
    if (whole.length > 21 || frac.length > 9) return null;
    var one = pow(10, frac.length);
    var scaledValue = BigInt(whole + frac) * mult;
    if (scaledValue % one !== 0n) return null;
    var v = scaledValue / one;
    if (v > 9223372036854775807n) return null;
    return String(v);
  }

  // ---- the page's format -------------------------------------------------

  // What the signed-in person chose, as the product put it in
  // <meta name="einheit-prefs"> (`numbers`: style, group, bytes). The
  // separator a browser's languages write is decided by the server
  // from Accept-Language (numbers.h, GroupForLanguages) and sent here
  // resolved, so this file has no table of its own and both sides
  // always write the same separator.
  var page = null;

  function current() {
    if (page) return page;
    page = { style: 'grouped', group: ',', bytes: 'binary' };
    if (typeof document === 'undefined') return page;
    var el = document.querySelector('meta[name="einheit-prefs"]');
    try {
      var p = el ? JSON.parse(el.getAttribute('content')) : null;
      var n = p && p.numbers;
      if (n) {
        if (n.style === 'compact') page.style = 'compact';
        if (typeof n.group === 'string') page.group = n.group;
        if (n.bytes === 'decimal') page.bytes = 'decimal';
      }
    } catch (e) { /* the defaults */ }
    return page;
  }

  // Change the page's format (a choice made on the Settings page).
  function setCurrent(f) {
    var now = current();
    page = {
      style: f.style || now.style,
      group: typeof f.group === 'string' ? f.group : now.group,
      bytes: f.bytes || now.bytes,
    };
    return page;
  }

  var api = {
    format: format, exact: exact, parse: parse, text: text,
    isNumber: isNumber,
    decimalMark: decimalMark, groupOf: groupOf, current: current,
    setCurrent: setCurrent,
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  root.ConsoleNumbers = api;
})(typeof window !== 'undefined' ? window : globalThis);
