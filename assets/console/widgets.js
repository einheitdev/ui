// widgets.js: typed fields for the console's forms. No framework, no
// build step, no dependency; loaded after console.js.
//
// The markup contract, the same for every type:
//
//   <label class="c-fld">
//     <span>Name<small class="c-fld-q">unit, range or "optional"</small></span>
//     <input name="..." data-w="TYPE">
//     <small class="c-fld-err" hidden></small>
//   </label>
//
// The name is the first child, the control the second, the refusal the
// last: three fixed places. The <small class="c-fld-err"> is added when
// the template leaves it out. Without this script the field is a plain
// input and the form posts as it always did: the server is the
// authority, and what is here mirrors it so that a slip is said where
// it is typed.
//
// What an input may say about itself:
//
//   data-w="TYPE"        one of TYPES below
//   data-w-list="SEP"    several values: "space" or "comma" is what
//                        they are joined with when the field is left;
//                        pasted spaces, commas, semicolons and line
//                        breaks all separate
//   data-w-optional      an empty field is valid (the default is that
//                        the form's own check, or `required`, decides:
//                        an empty field is never refused here unless
//                        the input is `required`)
//   data-w-min, -max     bounds of a number, a port or a prefix length
//   data-w-units="U"     what a number (`int`) takes beside digits:
//                        "group" (100,000 or 100.000), "si" (that, and
//                        1.5k, 2M), "bytes" (that, and 64KiB, 64kB).
//                        Without it a number is digits alone (a VLAN
//                        id, an option number). Such a field shows the
//                        number the way the person reads numbers when
//                        it is not focused and the plain value while
//                        it is edited; its `value`, a form's data and
//                        a [data-post] all give the plain integer.
//   data-w-words="a b"   words the field takes beside its type ("any")
//   data-w-msg="..."     the refusal to show in place of the type's own
//                        (the server's sentence, when the page has it);
//                        a {} in it is the value refused (one piece of a
//                        list), as the server's sentence quotes it
//   data-w-judge         judge the value the page was sent with, at
//                        once (a form the server gave back refused)
//
// A `secret` in an <input type="password"> gets a Show button. A
// [data-post] button with data-w-skip, or one that asks first
// (data-confirm: a removal), is not held by the form's fields.
//
// A type sets what a phone needs unless the template has said so:
// inputmode, autocomplete, autocapitalize, spellcheck. A refused field
// carries aria-invalid="true" and names its refusal with
// aria-describedby. `ConsoleWidgets.check(scope)` validates every field
// of a scope and focuses the first refused one; console.js calls it
// before a [data-post] is sent. `ConsoleWidgets.clear(scope)` takes the
// refusals of a scope back; a dialog that closes and a form that is
// reset have theirs taken back.
//
// tests/widget_vectors.json holds what each type takes and refuses. The
// C++ mirror (einheit/ui/widgets/validate.h) is tested against it by
// ctest, and this file by the product's browser check, so the two
// cannot drift apart unseen.
(function (root) {
  'use strict';

  // ---- validators: (value, opts) -> '' or why it is refused ---------

  function isInt(s) { return /^[0-9]+$/.test(s); }

  function ipv4(s) {
    var parts = s.split('.');
    if (parts.length !== 4) return false;
    for (var i = 0; i < 4; i++) {
      var p = parts[i];
      if (!/^[0-9]{1,3}$/.test(p)) return false;
      if (p.length > 1 && p.charAt(0) === '0') return false;
      if (Number(p) > 255) return false;
    }
    return true;
  }

  function ipv6(s) {
    if (s.indexOf(':') < 0 || /[^0-9a-fA-F:.]/.test(s)) return false;
    var halves = s.split('::');
    if (halves.length > 2) return false;
    var groups = 0;
    for (var h = 0; h < halves.length; h++) {
      if (halves[h] === '') continue;
      var parts = halves[h].split(':');
      for (var i = 0; i < parts.length; i++) {
        var p = parts[i];
        var last = h === halves.length - 1 && i === parts.length - 1;
        if (last && p.indexOf('.') >= 0) {
          if (!ipv4(p)) return false;
          groups += 2;
        } else {
          if (!/^[0-9a-fA-F]{1,4}$/.test(p)) return false;
          groups += 1;
        }
      }
    }
    return halves.length === 2 ? groups <= 7 : groups === 8;
  }

  function prefixOf(s, family) {
    var slash = s.indexOf('/');
    if (slash < 0) return null;
    var addr = s.slice(0, slash);
    var len = s.slice(slash + 1);
    if (!isInt(len) || len.length > 3) return null;
    if ((family !== 6) && ipv4(addr) && Number(len) <= 32) return 4;
    if ((family !== 4) && ipv6(addr) && Number(len) <= 128) return 6;
    return null;
  }

  function label(s) {
    return /^[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?$/.test(s);
  }

  function hostname(s) {
    if (s.length > 253 || s.charAt(0) === '-') return false;
    if (/^[0-9.]+$/.test(s)) return false;
    var labels = s.replace(/\.$/, '').split('.');
    for (var i = 0; i < labels.length; i++) {
      if (!label(labels[i])) return false;
    }
    return labels.length > 0;
  }

  function inRange(s, lo, hi) {
    if (!isInt(s) || s.length > 15) return false;
    var n = Number(s);
    return n >= lo && n <= hi;
  }

  function bound(opts, key, fallback) {
    var v = opts && opts[key];
    return v === undefined || v === null || v === '' ? fallback : Number(v);
  }

  function portOrRange(s) {
    var ends = s.split('-');
    if (ends.length === 1) return inRange(s, 1, 65535);
    if (ends.length !== 2) return false;
    return inRange(ends[0], 1, 65535) && inRange(ends[1], 1, 65535) &&
           Number(ends[0]) <= Number(ends[1]);
  }

  function ipv4Number(s) {
    var parts = s.split('.');
    return ((Number(parts[0]) << 24) | (Number(parts[1]) << 16) |
            (Number(parts[2]) << 8) | Number(parts[3])) >>> 0;
  }

  function ipv4Text(n) {
    return [n >>> 24, (n >>> 16) & 255, (n >>> 8) & 255, n & 255].join('.');
  }

  // A pool of addresses: <first>-<last>, or a network whose host
  // addresses it is (the network and broadcast addresses are not), so
  // /30 or wider and with its host bits clear.
  function ip4Range(v) {
    var slash = v.indexOf('/');
    if (slash >= 0) {
      var addr = v.slice(0, slash);
      var len = v.slice(slash + 1);
      if (ipv4(addr) && /^(0|[1-9][0-9]?)$/.test(len) && Number(len) <= 32) {
        var bits = Number(len);
        if (bits > 30) {
          return v + ' is too small to hand addresses out of: a prefix ' +
                 'needs to be /30 or wider';
        }
        var mask = bits === 0 ? 0 : (0xffffffff << (32 - bits)) >>> 0;
        var net = (ipv4Number(addr) & mask) >>> 0;
        if (net !== ipv4Number(addr)) {
          return v + ' has host bits set: the network is ' + ipv4Text(net) +
                 '/' + bits;
        }
        return '';
      }
    } else {
      var ends = v.split('-');
      if (ends.length === 2 && ipv4(ends[0]) && ipv4(ends[1])) return '';
    }
    return v + ' is not a range of two IPv4 addresses or a prefix, like ' +
           '192.0.2.100-192.0.2.200 or 192.0.2.0/24';
  }

  // How the person reads numbers (numbers.js), with what a field or a
  // vector says in place of it.
  function numFormat(opts) {
    var N = root.ConsoleNumbers;
    var base = N && N.current ? N.current()
                              : { style: 'grouped', group: ',',
                                  bytes: 'binary' };
    return {
      style: base.style,
      group: opts && opts.group !== undefined && opts.group !== null
          ? opts.group : base.group,
      bytes: opts && opts.bytes ? opts.bytes : base.bytes,
    };
  }

  var TYPES = {
    ipv4: {
      mode: 'decimal', example: '192.0.2.1',
      check: function (v) {
        return ipv4(v) ? '' : v + ' is not an IPv4 address, like 192.0.2.1';
      },
    },
    ipv6: {
      mode: 'text', example: '2001:db8::1',
      check: function (v) {
        return ipv6(v) ? ''
            : v + ' is not an IPv6 address, like 2001:db8::1';
      },
    },
    ip: {
      mode: 'text', example: '192.0.2.1',
      check: function (v) {
        return ipv4(v) || ipv6(v) ? ''
            : v + ' is not an address, like 192.0.2.1 or 2001:db8::1';
      },
    },
    cidr4: {
      mode: 'text', example: '192.0.2.0/24',
      check: function (v) {
        return prefixOf(v, 4) ? ''
            : v + ' is not an IPv4 prefix, like 192.0.2.0/24';
      },
    },
    cidr: {
      mode: 'text', example: '192.0.2.0/24',
      check: function (v) {
        return prefixOf(v, 0) ? ''
            : v + ' is not an address with its prefix length, like ' +
              '192.0.2.0/24 or 2001:db8::/64';
      },
    },
    'ip-or-cidr': {
      mode: 'text', example: '192.0.2.0/24',
      check: function (v) {
        return ipv4(v) || ipv6(v) || prefixOf(v, 0) ? ''
            : v + ' is not an address or a prefix, like 192.0.2.7 or ' +
              '192.0.2.0/24';
      },
    },
    'ip4-or-cidr4': {
      mode: 'text', example: '192.0.2.0/24',
      check: function (v) {
        return ipv4(v) || prefixOf(v, 4) ? ''
            : v + ' is not an IPv4 address or prefix, like 192.0.2.7 or ' +
              '192.0.2.0/24';
      },
    },
    'ip4-range': {
      mode: 'text', example: '192.0.2.100-192.0.2.200 or 192.0.2.0/24',
      check: ip4Range,
    },
    mac: {
      mode: 'text', example: '52:54:00:f1:00:aa',
      tidy: function (v) {
        var hex = v.replace(/[-:.\s]/g, '');
        if (!/^[0-9a-fA-F]{12}$/.test(hex)) return v;
        return hex.toLowerCase().match(/../g).join(':');
      },
      check: function (v) {
        return /^([0-9a-f]{2}:){5}[0-9a-f]{2}$/.test(v) ? ''
            : v + ' is not a MAC address, like 52:54:00:f1:00:aa';
      },
    },
    port: {
      mode: 'numeric', example: '443',
      check: function (v) {
        return inRange(v, 1, 65535) ? ''
            : v + ' is not a port: a number from 1 to 65535';
      },
    },
    'port-range': {
      mode: 'text', example: '8000-8010',
      check: function (v) {
        return portOrRange(v) ? ''
            : v + ' is not a port or a range of ports, like 443 or ' +
              '8000-8010';
      },
    },
    host: {
      mode: 'url', example: 'ntp.example.net',
      check: function (v) {
        return ipv4(v) || ipv6(v) || hostname(v) ? ''
            : v + ' is not an address or a host name';
      },
    },
    hostname: {
      mode: 'url', example: 'nas.lab.example',
      check: function (v) {
        return hostname(v) ? ''
            : v + ' is not a host name: letters, digits and hyphens, ' +
              'joined by dots';
      },
    },
    ifname: {
      mode: 'text', example: 'lan0v120',
      check: function (v) {
        return /^[A-Za-z][A-Za-z0-9_.-]{0,14}$/.test(v) ? ''
            : v + ' is not an interface name: a letter, then at most ' +
              '14 letters, digits, ".", "_" or "-"';
      },
    },
    ident: {
      mode: 'text', example: 'blocked',
      check: function (v) {
        return /^[A-Za-z_][A-Za-z0-9_]{0,62}$/.test(v) ? ''
            : v + ' is not a name: letters, digits and _, starting ' +
              'with a letter';
      },
    },
    // One name of a device (a DHCP host name): no dots.
    label: {
      mode: 'text', example: 'bench-3',
      check: function (v) {
        return /^[A-Za-z0-9][A-Za-z0-9_-]{0,62}$/.test(v) ? ''
            : v + ' is not a name: letters, digits, - and _, starting ' +
              'with a letter or a digit';
      },
    },
    int: {
      mode: 'numeric', example: '',
      // 100,000, 1.5k or 64KiB is the integer it reads as; what reads
      // as none stays as typed, to be refused in the person's words.
      tidy: function (v, opts) {
        if (!opts || !opts.units || !root.ConsoleNumbers) return v;
        var n = root.ConsoleNumbers.parse(v, opts.units, numFormat(opts));
        return n === null ? v : n;
      },
      check: function (v, opts) {
        var lo = bound(opts, 'min', 0);
        var hi = bound(opts, 'max', 4294967295);
        return inRange(v, lo, hi) ? ''
            : v + ' is not a number from ' + lo + ' to ' + hi;
      },
    },
    duration: {
      mode: 'text', example: '12h',
      tidy: function (v) { return v.replace(/\s+/g, '').toLowerCase(); },
      check: function (v) {
        return /^[1-9][0-9]{0,8}[smhd]?$/.test(v) || v === 'infinite' ? ''
            : v + ' is not a time: a number of seconds, or one with ' +
              's, m, h or d, like 30m or 12h';
      },
    },
    path: {
      mode: 'text', example: '/etc/f/tables/blocked.txt',
      check: function (v) {
        return v.charAt(0) === '/' && !/["\\\s]/.test(v) ? ''
            : v + ' is not an absolute path without spaces or quotes';
      },
    },
    pem: {
      mode: 'text', example: '-----BEGIN CERTIFICATE-----',
      tidy: function (v) { return v.replace(/\r\n?/g, '\n').trim(); },
      whole: true,
      check: function (v) {
        var blocks = v.match(
            /-----BEGIN ([A-Z0-9 ]+)-----[A-Za-z0-9+\/=\s]+-----END \1-----/g);
        var rest = v.replace(
            /-----BEGIN ([A-Z0-9 ]+)-----[A-Za-z0-9+\/=\s]+-----END \1-----/g,
            '').trim();
        return blocks && rest === '' ? ''
            : 'This is not PEM text: it begins with -----BEGIN and ends ' +
              'with -----END';
      },
    },
    // What is typed is the secret: nothing is trimmed or judged.
    secret: {
      mode: 'text', example: '', keepCase: true, whole: true, raw: true,
      check: function () { return ''; },
    },
    comment: {
      mode: 'text', example: '', keepCase: true, spell: true, whole: true,
      check: function (v) {
        return /[\x00-\x1f\x7f]/.test(v)
            ? 'A comment is one line of text' : '';
      },
    },
    // OpenSSH public keys, one per line, as a .pub file holds them.
    'ssh-pubkey': {
      mode: 'text', example: 'ssh-ed25519 AAAA... name', keepCase: true,
      whole: true,
      tidy: function (v) { return sshTidy(v); },
      check: function (v) { return sshCheck(v); },
    },
  };

  // ---- ssh-pubkey -----------------------------------------------------
  //
  // The type, the key in base64 and a comment, held to the key type's
  // layout exactly. No options before the type (command=, from=), no
  // certificates, no DSA, no RSA under 3072 bits; a private key pasted
  // by mistake is named as one and never sent.

  var SSH_TYPES = [
    'ssh-ed25519', 'ecdsa-sha2-nistp256', 'ecdsa-sha2-nistp384',
    'ecdsa-sha2-nistp521', 'ssh-rsa', 'sk-ssh-ed25519@openssh.com',
    'sk-ecdsa-sha2-nistp256@openssh.com',
  ];
  var SSH_DAMAGED = 'The key\'s data is damaged: copy the whole line again';
  var B64 =
      'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';

  function sshTidy(v) {
    return v.split(/\r\n?|\n/).map(function (line) {
      return line.replace(/[ \t\f\v]+/g, ' ').trim();
    }).filter(function (line) { return line !== ''; }).join('\n');
  }

  // Strict base64 to an array of bytes, or null.
  function b64bytes(s) {
    if (s === '' || s.length % 4 !== 0) return null;
    var out = [];
    for (var i = 0; i < s.length; i += 4) {
      var v = [], pad = 0;
      for (var k = 0; k < 4; k++) {
        var c = s.charAt(i + k);
        if (c === '=') {
          if (i + 4 !== s.length || k < 2) return null;
          v.push(0);
          pad++;
        } else {
          if (pad) return null;
          var n = B64.indexOf(c);
          if (n < 0) return null;
          v.push(n);
        }
      }
      var w = (v[0] << 18) | (v[1] << 12) | (v[2] << 6) | v[3];
      out.push((w >> 16) & 0xff);
      if (pad < 2) out.push((w >> 8) & 0xff);
      if (pad < 1) out.push(w & 0xff);
    }
    return out;
  }

  // The SSH wire format's `string` at blob.at, or null.
  function sshString(blob) {
    var b = blob.bytes, at = blob.at;
    if (b.length - at < 4) return null;
    var len = ((b[at] << 24) >>> 0) + (b[at + 1] << 16) + (b[at + 2] << 8) +
        b[at + 3];
    if (len > b.length - at - 4) return null;
    blob.at = at + 4 + len;
    return b.slice(at + 4, at + 4 + len);
  }

  function asText(bytes) {
    return bytes === null ? null : String.fromCharCode.apply(null, bytes);
  }

  function mpintBits(m) {
    if (m === null || m.length === 0 || (m[0] & 0x80)) return -1;
    var i = 0;
    while (i < m.length && m[i] === 0) i++;
    if (i === m.length) return -1;
    var top = 0;
    for (var c = m[i]; c; c >>= 1) top++;
    return (m.length - i - 1) * 8 + top;
  }

  function sshBlob(type, bytes) {
    var blob = { bytes: bytes, at: 0 };
    if (asText(sshString(blob)) !== type) return SSH_DAMAGED;
    var a, b, c;
    if (type === 'ssh-ed25519') {
      a = sshString(blob);
      if (a === null || a.length !== 32) return SSH_DAMAGED;
    } else if (type === 'sk-ssh-ed25519@openssh.com') {
      a = sshString(blob);
      if (a === null || a.length !== 32) return SSH_DAMAGED;
      b = sshString(blob);
      if (b === null || b.length === 0) return SSH_DAMAGED;
    } else if (type.indexOf('ecdsa-sha2-') === 0 ||
               type === 'sk-ecdsa-sha2-nistp256@openssh.com') {
      var sk = type.indexOf('sk-') === 0;
      var curve = sk ? 'nistp256' : type.substring(11);
      var point = curve === 'nistp256' ? 65 : curve === 'nistp384' ? 97 : 133;
      if (asText(sshString(blob)) !== curve) return SSH_DAMAGED;
      b = sshString(blob);
      if (b === null || b.length !== point || b[0] !== 4) return SSH_DAMAGED;
      if (sk) {
        c = sshString(blob);
        if (c === null || c.length === 0) return SSH_DAMAGED;
      }
    } else if (type === 'ssh-rsa') {
      a = sshString(blob);
      b = sshString(blob);
      if (a === null || b === null) return SSH_DAMAGED;
      var bits = mpintBits(b);
      if (mpintBits(a) < 0 || bits < 0) return SSH_DAMAGED;
      if (bits < 3072) {
        return 'This RSA key has ' + bits + ' bits: 3072 or more are taken';
      }
      if (bits > 16384) {
        return 'This RSA key has ' + bits + ' bits: at most 16384 are taken';
      }
    }
    return blob.at === bytes.length ? '' : SSH_DAMAGED;
  }

  function sshLine(line) {
    if (line.length > 16384) return SSH_DAMAGED;
    var words = line.split(' ');
    var type = words[0];
    if (SSH_TYPES.indexOf(type) < 0) {
      if (type.indexOf('-cert-v01@openssh.com') >= 0) {
        return 'A certificate is not taken: paste the plain public key';
      }
      for (var i = 1; i < words.length; i++) {
        if (SSH_TYPES.indexOf(words[i]) >= 0) {
          return 'Options before the key, like command= or from=, are ' +
              'not taken: paste the key alone, starting with its type';
        }
      }
      if (/^(ssh-|ecdsa-|sk-)|@openssh\.com/.test(type) &&
          type.indexOf('=') < 0) {
        return type + ' keys are not taken: use ed25519, ECDSA, RSA of ' +
            '3072 bits or more, or a security key';
      }
      return 'This is not an SSH public key: a line like ssh-ed25519 ' +
          'AAAA... name';
    }
    if (words.length < 2) return SSH_DAMAGED;
    var bytes = b64bytes(words[1]);
    if (bytes === null) return SSH_DAMAGED;
    var why = sshBlob(type, bytes);
    if (why) return why;
    var comment = words.slice(2).join(' ');
    if (/[\x00-\x1f\x7f]/.test(comment)) {
      return 'The comment after the key is one line of text';
    }
    if (comment.length > 256) {
      return 'The comment after the key is longer than 256 characters';
    }
    return '';
  }

  function sshCheck(v) {
    if (v.indexOf('PRIVATE KEY-----') >= 0 ||
        v.indexOf('PuTTY-User-Key-File') >= 0) {
      return 'This is a private key: paste the public key instead, the ' +
          'line in the .pub file. A private key is never kept';
    }
    if (v.indexOf('BEGIN SSH2 PUBLIC KEY') >= 0) {
      return 'This is an SSH2 key file: convert it with ssh-keygen -i -f ' +
          '<file> and paste the line that prints';
    }
    var lines = v.split('\n').filter(function (l) { return l !== ''; });
    if (lines.length > 20) return 'At most 20 keys at once';
    for (var i = 0; i < lines.length; i++) {
      var why = sshLine(lines[i]);
      if (!why) continue;
      return lines.length > 1 ? 'Line ' + (i + 1) + ': ' + why : why;
    }
    return '';
  }

  // ---- one value, or a list of them -----------------------------------

  function words(opts) {
    var w = opts && opts.words;
    if (!w) return [];
    return Array.isArray(w) ? w : String(w).split(/\s+/).filter(Boolean);
  }

  function split(value) {
    return value.split(/[\s,;]+/).filter(Boolean);
  }

  // What the field holds once it is left: trimmed, separators made one.
  function tidy(type, value, opts) {
    var t = TYPES[type];
    if (!t || t.raw) return value;
    var one = function (v) {
      v = v.trim();
      if (!t.keepCase && !t.whole && type !== 'ifname' && type !== 'ident' &&
          type !== 'label' &&
          type !== 'path') {
        v = v.toLowerCase();
      }
      return t.tidy ? t.tidy(v, opts) : v;
    };
    if (opts && opts.list && !t.whole) {
      // A MAC written with spaces would be split: lists of MACs are not
      // offered, so nothing here needs to guess.
      return split(value).map(one).join(opts.list === 'comma' ? ', ' : ' ');
    }
    return one(value);
  }

  function validate(type, value, opts) {
    var t = TYPES[type];
    if (!t) return '';
    opts = opts || {};
    var v = tidy(type, String(value === undefined ? '' : value), opts);
    if (v === '') {
      return opts.required ? 'This field is needed' : '';
    }
    var extra = words(opts);
    var items = opts.list && !t.whole ? split(v) : [v];
    for (var i = 0; i < items.length; i++) {
      if (extra.indexOf(items[i]) >= 0) continue;
      var why = t.check(items[i], opts);
      // The product's own sentence; a {} in it is the refused value.
      if (why) return opts.msg ? opts.msg.split('{}').join(items[i])
                               : why;
    }
    return '';
  }

  var api = { TYPES: TYPES, validate: validate, tidy: tidy };

  // ---- the page -------------------------------------------------------

  if (typeof document === 'undefined') {
    if (typeof module !== 'undefined') module.exports = api;
    root.ConsoleWidgets = api;
    return;
  }
  var doc = document;
  var count = 0;

  function optsOf(input) {
    var d = input.dataset;
    return {
      list: d.wList || '', min: d.wMin, max: d.wMax, words: d.wWords || '',
      msg: d.wMsg || '', required: input.required, units: d.wUnits || '',
    };
  }

  function errOf(input) {
    var fld = input.closest('.c-fld') || input.parentElement;
    var err = fld.querySelector(':scope > .c-fld-err');
    if (!err) {
      err = doc.createElement('small');
      err.className = 'c-fld-err';
      err.hidden = true;
      fld.appendChild(err);
    }
    if (!err.id) err.id = 'c-w-err-' + (++count);
    return err;
  }

  function show(input, why) {
    var err = errOf(input);
    var ids = (input.getAttribute('aria-describedby') || '')
        .split(/\s+/).filter(function (x) { return x && x !== err.id; });
    if (why) {
      err.textContent = why;
      err.hidden = false;
      input.setAttribute('aria-invalid', 'true');
      ids.push(err.id);
    } else {
      err.textContent = '';
      err.hidden = true;
      input.removeAttribute('aria-invalid');
    }
    if (ids.length) input.setAttribute('aria-describedby', ids.join(' '));
    else input.removeAttribute('aria-describedby');
  }

  function usable(input) {
    return !input.disabled && !input.readOnly &&
           (!input.checkVisibility || input.checkVisibility());
  }

  // Validate one field as it stands; the refusal, or ''.
  function judge(input, quiet) {
    var type = input.dataset.w;
    if (!TYPES[type] || !usable(input)) { show(input, ''); return ''; }
    var opts = optsOf(input);
    var neat = tidy(type, input.value, opts);
    if (!quiet && neat !== input.value) input.value = neat;
    var why = validate(type, neat, opts);
    show(input, why);
    return why;
  }

  function dress(input) {
    var t = TYPES[input.dataset.w];
    if (!t || input.dataset.wReady) return;
    input.dataset.wReady = 'true';
    var set = function (name, value) {
      if (!input.hasAttribute(name)) input.setAttribute(name, value);
    };
    var units = input.dataset.wUnits;
    // A letter (1.5k, 64KiB) needs a keyboard with letters.
    set('inputmode', units === 'si' || units === 'bytes' ? 'text' : t.mode);
    set('autocomplete', 'off');
    set('autocapitalize', 'none');
    set('autocorrect', 'off');
    set('spellcheck', t.spell ? 'true' : 'false');
    if (t.example && !input.dataset.wList) set('placeholder', t.example);
    errOf(input);
    if (input.dataset.w === 'secret' && input.type === 'password') {
      reveal(input);
    }
    if (input.dataset.w === 'int' && units && input.tagName === 'INPUT') {
      numberField(input);
    }
    // A form the server sent back with what it refused says so at once.
    if (input.hasAttribute('data-w-judge')) judge(input, true);
  }

  // A number field with units: shown the person's way when it is not
  // focused (100,000 or 100.0k), the plain value while it is edited, and
  // its `value` is always the plain integer when it reads as one, so
  // every reader of the form (a [data-post], a page's own script, a
  // form's data) sends what the server takes. The text in the box is
  // the element's own value; `value` on this element is a property of
  // its own over it.
  var VALUE = typeof HTMLInputElement !== 'undefined'
      ? Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value')
      : null;

  function numberField(input) {
    var N = root.ConsoleNumbers;
    if (!N || !VALUE || input.wNumber) return;
    var plain = null;
    var shown = null;
    var units = input.dataset.wUnits;
    function raw() { return VALUE.get.call(input); }
    function put(v) { VALUE.set.call(input, v); }
    // `leaving`: the field is being left, whatever activeElement says
    // while the event is under way.
    function show(leaving) {
      plain = null;
      shown = null;
      if (leaving !== true && doc.activeElement === input) return;
      var f = numFormat({});
      var p = N.parse(raw(), units, f);
      if (p === null) return;
      // A field that takes no letter is shown with none.
      if (units === 'group') f.style = 'grouped';
      plain = p;
      shown = N.format(p, units === 'bytes' ? 'bytes' : 'count', f);
      put(shown);
    }
    Object.defineProperty(input, 'value', {
      configurable: true,
      get: function () {
        var r = raw();
        if (shown !== null && r === shown) return plain;
        var p = N.parse(r, units, numFormat({}));
        return p === null ? r : p;
      },
      set: function (v) { put(v); show(); },
    });
    // focusin and focusout, not focus and blur: a window without the
    // system's focus, and a script that leaves a field, send only these.
    input.addEventListener('focusin', function () {
      if (shown !== null && raw() === shown) put(plain);
      plain = null;
      shown = null;
    });
    input.addEventListener('focusout', function () { show(true); });
    input.wNumber = { show: show };
    show();
  }

  // Show every number field of a scope again: the person changed how
  // they read numbers, or a form was reset.
  function renumber(scope) {
    var list = (scope || doc).querySelectorAll('input[data-w-units]');
    for (var i = 0; i < list.length; i++) {
      if (list[i].wNumber) list[i].wNumber.show();
    }
  }

  // A secret can be looked at while it is typed: a button in the field.
  function reveal(input) {
    var box = doc.createElement('span');
    box.className = 'c-fld-box';
    input.parentNode.insertBefore(box, input);
    box.appendChild(input);
    var btn = doc.createElement('button');
    btn.type = 'button';
    btn.className = 'c-fld-reveal';
    btn.textContent = 'Show';
    btn.setAttribute('aria-pressed', 'false');
    btn.setAttribute('aria-label', 'Show what is typed');
    btn.disabled = input.disabled;
    btn.addEventListener('click', function () {
      var on = input.type === 'password';
      input.type = on ? 'text' : 'password';
      btn.textContent = on ? 'Hide' : 'Show';
      btn.setAttribute('aria-pressed', on ? 'true' : 'false');
    });
    box.appendChild(btn);
  }

  function attach(scope) {
    var list = (scope || doc).querySelectorAll('[data-w]');
    for (var i = 0; i < list.length; i++) dress(list[i]);
  }

  // Every field of a scope; focuses the first refused one. True when
  // nothing is refused.
  function check(scope) {
    var list = (scope || doc).querySelectorAll('[data-w]');
    var first = null;
    for (var i = 0; i < list.length; i++) {
      dress(list[i]);
      if (judge(list[i]) && !first) first = list[i];
    }
    if (first) first.focus();
    return !first;
  }

  // Take back every refusal of a scope: a sheet that is closed is
  // opened again for another entry, and says nothing of the last one.
  function clear(scope) {
    var list = (scope || doc).querySelectorAll('[data-w]');
    for (var i = 0; i < list.length; i++) show(list[i], '');
  }

  function step(input, by) {
    var opts = optsOf(input);
    var lo = bound(opts, 'min', 0);
    var hi = bound(opts, 'max', 4294967295);
    var now = isInt(input.value.trim()) ? Number(input.value.trim())
                                        : (by > 0 ? lo - 1 : lo + 1);
    input.value = String(Math.min(hi, Math.max(lo, now + by)));
    input.dispatchEvent(new Event('input', { bubbles: true }));
  }

  function init() {
    attach(doc);
    doc.addEventListener('focusout', function (e) {
      if (e.target.matches && e.target.matches('[data-w]')) judge(e.target);
    });
    doc.addEventListener('input', function (e) {
      var input = e.target;
      if (!input.matches || !input.matches('[data-w]')) return;
      // While typing, a refusal goes away as soon as the value is taken
      // and a new one waits until the field is left.
      if (input.getAttribute('aria-invalid') === 'true') {
        var opts = optsOf(input);
        if (!validate(input.dataset.w, input.value, opts)) show(input, '');
      }
    });
    doc.addEventListener('paste', function (e) {
      var input = e.target;
      if (!input.matches || !input.matches('input[data-w]')) return;
      // A one-line input drops the line breaks of what is pasted, so a
      // column copied from a table would run together ("4438000"). They
      // are made separators here (a space), and a single value pasted
      // with a line break after it loses it.
      var text = e.clipboardData && e.clipboardData.getData('text/plain');
      if (text && /[\r\n]/.test(text)) {
        e.preventDefault();
        var flat = text.replace(/\s*[\r\n]+\s*/g, ' ').trim();
        var at = input.selectionStart === null ? input.value.length
                                                : input.selectionStart;
        var end = input.selectionEnd === null ? at : input.selectionEnd;
        input.setRangeText(flat, at, end, 'end');
        input.dispatchEvent(new Event('input', { bubbles: true }));
      }
      setTimeout(function () { judge(input); }, 0);
    });
    // close and reset do not bubble from a dialog or a form: caught on
    // the way down.
    doc.addEventListener('close', function (e) {
      if (e.target.tagName === 'DIALOG') clear(e.target);
    }, true);
    doc.addEventListener('reset', function (e) {
      clear(e.target);
      var form = e.target;
      setTimeout(function () { renumber(form); }, 0);
    }, true);
    // A form posted without a script of its own sends the plain
    // integer of a number field, not the text it shows.
    doc.addEventListener('formdata', function (e) {
      var list = e.target.querySelectorAll('input[data-w-units][name]');
      for (var i = 0; i < list.length; i++) {
        if (list[i].wNumber && !list[i].disabled) {
          e.formData.set(list[i].name, list[i].value);
        }
      }
    });
    doc.addEventListener('keydown', function (e) {
      var input = e.target;
      if (!input.matches || !input.matches('input[data-w]')) return;
      var type = input.dataset.w;
      if ((type === 'int' || type === 'port') && !input.dataset.wList &&
          (e.key === 'ArrowUp' || e.key === 'ArrowDown') && usable(input)) {
        e.preventDefault();
        step(input, e.key === 'ArrowUp' ? 1 : -1);
      }
    });
    new MutationObserver(function (records) {
      for (var i = 0; i < records.length; i++) {
        var added = records[i].addedNodes;
        for (var j = 0; j < added.length; j++) {
          if (added[j].nodeType === 1) attach(added[j].parentNode || doc);
        }
      }
    }).observe(doc.documentElement, { childList: true, subtree: true });
    doc.documentElement.dataset.widgetsReady = 'true';
  }

  api.attach = attach;
  api.check = check;
  api.clear = clear;
  api.renumber = renumber;
  api.judge = judge;
  root.ConsoleWidgets = api;
  if (doc.readyState === 'loading') {
    doc.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})(typeof window !== 'undefined' ? window : globalThis);
