/* Menu wheel preview: the HUD list screen as it will look on the glass (466x466).
   The text rows are drawn from the same JetBrains-Mono glyphs as the firmware font
   (rendered here with a canvas font — close enough for layout).
   Run: node menu.mjs [out.png]                                                     */
import zlib from 'node:zlib';
import fs from 'node:fs';

const SCR = 466;
const ROW = 76;            /* px between rows */
const LENS_X = 80, LENS_W = 320, LENS_H = 56;

const COL = { BG: 0x000000, TEXT: 0xEAF6FF, DIM: 0x5E8CA0, FAINT: 0x0D2B3A, PANEL: 0x072533,
              ACCENT: 0x22D3FF, MUTE: 0x3A6A80, OFF: 0x08283A, GRID: 0x062033 };

const apps = ['Часы', 'Шумомер', 'Таймер', 'Секундомер', 'Игры'];
const games = ['Шарик', 'Крестики-нолики', 'Шар-восьмёрка', 'Монетка', 'Кубик', 'Лабиринт'];

function render(menu /* {title, items, pos, battery} */) {
  const px = Buffer.alloc(SCR * SCR * 3);
  const set = (x, y, c) => { if (x < 0 || y < 0 || x >= SCR || y >= SCR) return; const i = (y * SCR + x) * 3;
    px[i] = c >> 16 & 255; px[i + 1] = c >> 8 & 255; px[i + 2] = c & 255; };

  /* the dot grid background */
  for (let y = 0; y < SCR; y++) for (let x = 0; x < SCR; x++)
    if ((x % 11 === 7 || x % 11 === 8) && (y % 11 === 7 || y % 11 === 8)) set(x, y, COL.GRID);

  /* the round glass mask */
  const inGlass = (x, y) => Math.hypot(x - SCR / 2, y - SCR / 2) <= 233;

  const text = (x, y, size, color, s, mono) => { /* crude but proportional bitmap font */
    let cx = x;
    for (const ch of s) {
      const w = drawChar(cx, y, size, color, ch);
      cx += w + Math.round(size * 0.45);
    }
    return cx - x;
  };
  /* 5x7 dot glyphs, enough for the row names and headers */
  const G = {
    'А': ['01110','10001','10001','11111','10001','10001','10001'], 'Б': ['11110','10000','11110','10001','10001','10001','11110'],
    'В': ['11110','10001','10001','11110','10001','10001','11110'], 'Г': ['11111','10000','10000','10000','10000','10000','10000'],
    'Д': ['00110','01010','01010','01010','11111','10001','01110'], 'Е': ['11111','10000','10000','11110','10000','10000','11111'],
    'Ж': ['10101','10101','10101','11111','10101','10101','10101'], 'З': ['01110','10001','00001','00110','00001','10001','01110'],
    'И': ['10001','10001','10011','10101','11001','10001','10001'], 'Й': ['01010','00000','10001','10011','10101','11001','10001'],
    'К': ['10001','10010','10100','11000','10100','10010','10001'], 'Л': ['00111','01001','01001','10001','10001','10001','10001'],
    'М': ['10001','11011','10101','10101','10001','10001','10001'], 'Н': ['10001','10001','10001','11111','10001','10001','10001'],
    'О': ['01110','10001','10001','10001','10001','10001','01110'], 'П': ['11111','10001','10001','10001','10001','10001','10001'],
    'Р': ['11110','10001','10001','11110','10000','10000','10000'], 'С': ['01110','10001','10000','10000','10000','10001','01110'],
    'Т': ['11111','00100','00100','00100','00100','00100','00100'], 'У': ['10001','10001','10001','01110','00001','10001','01110'],
    'Ф': ['00100','01110','10101','10101','01110','00100','00100'], 'Х': ['10001','10001','01010','00100','01010','10001','10001'],
    'Ц': ['10001','10001','10001','10001','10001','10001','11111'], 'Ч': ['10001','10001','10001','01111','00001','00001','00001'],
    'Ш': ['10101','10101','10101','10101','10101','10101','10101'], 'Щ': ['10101','10101','10101','10101','10101','10101','11111'],
    'Ъ': ['11110','00100','00100','00110','00101','00100','00110'], 'Ы': ['10001','10001','10001','11110','10001','10001','11110'],
    'Ь': ['10000','10000','10000','11110','10001','10001','11110'], 'Э': ['01110','10001','00001','00111','00001','10001','01110'],
    'Ю': ['10010','10101','10101','11101','10101','10101','10010'], 'Я': ['01111','10001','10001','01111','00101','01001','10001'],
    'Ё': ['01010','01110','10001','11110','10000','10000','11111'],
    '0': ['01110','10011','10101','10101','10101','11001','01110'], '1': ['00100','01100','00100','00100','00100','00100','01110'],
    '2': ['01110','10001','00001','00010','00100','01000','11111'], '3': ['11110','00001','00001','01110','00001','00001','11110'],
    '4': ['00010','00110','01010','10010','11111','00010','00010'], '5': ['11111','10000','11110','00001','00001','10001','01110'],
    '6': ['00110','01000','10000','11110','10001','10001','01110'], '7': ['11111','00001','00010','00100','01000','01000','01000'],
    '8': ['01110','10001','10001','01110','10001','10001','01110'], '9': ['01110','10001','10001','01111','00001','00010','01100'],
    ':': ['00000','00100','00000','00000','00000','00100','00000'], '.': ['00000','00000','00000','00000','00000','00100','00100'],
    '/': ['00001','00010','00010','00100','01000','01000','10000'], ' ': ['00000','00000','00000','00000','00000','00000','00000'],
    '-': ['00000','00000','00000','11111','00000','00000','00000'], '%': ['11001','11010','00010','00100','01000','01011','10011'],
    '+': ['00000','00100','00100','11111','00100','00100','00000'],
  };
  function drawChar(x0, y0, size, color, ch) {
    const rows = G[ch]; if (!rows) return size;
    const p = Math.max(1, Math.round(size / 7));
    let w = 0;
    for (let r = 0; r < 7; r++) for (let c = 0; c < rows[r].length; c++) {
      if (rows[r][c] === '1') { w = Math.max(w, c + 1);
        for (let dy = 0; dy < p; dy++) for (let dx = 0; dx < p; dx++) set(x0 + c * p + dx, y0 + r * p + dy, color);
      }
    }
    return w * p;
  }

  /* the header: JARVIS // ... with the cursor block and the rule */
  text(145, 40, 11, COL.TEXT, menu.title);
  text(145 + menu.title.length * 17 + 8, 40, 11, COL.TEXT, ' '); /* the cursor */
  for (let x = 145; x < 321; x++) { set(x, 66, COL.TEXT); set(x, 67, COL.TEXT); }

  /* the battery at the top */
  const bat = menu.battery;
  const bx = SCR / 2 - 19;
  for (let y = 0; y < 16; y++) for (let x = 0; x < 34; x++) {
    const border = (x < 2 || x >= 32 || y < 2 || y >= 14);
    const inner = !border && x > 3 && x < 3 + 2 + 26 * bat / 100 && y > 3 && y < 12;
    if (border) set(bx + x, 14 + y, COL.DIM);
    else if (inner) set(bx + x, 14 + y, bat < 20 ? 0xFF453A : bat < 50 ? 0xFFB340 : 0x22D3FF);
  }
  for (let y = 4; y < 12; y++) for (let x = 0; x < 3; x++) set(bx + 34 + x + 2, 14 + y + 2, COL.DIM);

  const n = menu.items.length;
  /* the rows, scaled by distance from the middle */
  for (let i = 0; i < n; i++) {
    const d = i - menu.pos;
    if (Math.abs(d) > 1.9) continue;
    const scale = Math.abs(d) < 1 ? 36 - Math.abs(d) * 10 : Math.abs(d) < 2 ? 26 - (Math.abs(d) - 1) * 6 : 20;
    const size = Math.round(scale / 36 * 22);
    const y = Math.round(SCR / 2 + d * ROW) - Math.round(size * 3.5);
    let ink = COL.DIM;
    if (Math.abs(d) < 1) ink = mix(COL.MUTE, COL.DIM, Math.max(0, Math.abs(d) - 0));
    const inLens = Math.abs(d) <= 0.4;
    const label = String(i + 1).padStart(2, '0') + '  ' + menu.items[i].toUpperCase();
    if (inLens) {
      /* the lens: an ink plate with the row in bg colour, the cursor after */
      for (let yy = SCR / 2 - LENS_H / 2; yy < SCR / 2 + LENS_H / 2; yy++)
        for (let x = LENS_X; x < LENS_X + LENS_W; x++) if (inGlass(x, yy)) set(x, yy, COL.TEXT);
      const lx = 96, ly = SCR / 2 - Math.round(size * 3.5);
      text(lx, ly, size, COL.BG, label);
      text(lx + label.length * (size + Math.round(size * 0.45)), ly, size, COL.BG, ' '); /* cursor */
    } else {
      text(96, y, size, ink, label);
    }
  }

  /* the scroll cells on the right */
  const top = SCR / 2 - (n * 11 - 2) / 2;
  for (let i = 0; i < n; i++)
    for (let yy = 0; yy < 9; yy++) for (let xx = 0; xx < 9; xx++)
      set(405 + xx, top + i * 11 + yy, i === Math.round(menu.pos) ? COL.TEXT : COL.OFF);

  /* the footer hint */
  const fw = menu.footer.length * 14; text(SCR / 2 - fw / 2, 392, 10, COL.DIM, menu.footer.toUpperCase());

  /* mask outside the glass */
  for (let y = 0; y < SCR; y++) for (let x = 0; x < SCR; x++)
    if (!inGlass(x, y)) { const i = (y * SCR + x) * 3; px[i] = 8; px[i + 1] = 8; px[i + 2] = 10; }
  return px;
}
function mix(a, b, t) { t = Math.max(0, Math.min(1, t));
  return ((a >> 16 & 255) + ((b >> 16 & 255) - (a >> 16 & 255)) * t) << 16 |
         (((a >> 8 & 255) + ((b >> 8 & 255) - (a >> 8 & 255)) * t) & 255) << 8 |
         ((a & 255) + ((b & 255) - (a & 255)) * t) & 255; }

/* ---------- PNG ---------- */
function crc32(buf) { let c, table = crc32.table;
  if (!table) { table = crc32.table = new Int32Array(256);
    for (let n = 0; n < 256; n++) { c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; table[n] = c; } }
  c = -1; for (let i = 0; i < buf.length; i++) c = table[(c ^ buf[i]) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0; }
function chunk(type, data) { const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const t = Buffer.from(type); const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(Buffer.concat([t, data])));
  return Buffer.concat([len, t, data, crc]); }
function writePNG(path, w, h, rgb24) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) { raw[y * (w * 3 + 1)] = 0; rgb24.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3); }
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
  const png = Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
    chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]);
  fs.writeFileSync(path, png); console.log(path, w + 'x' + h);
}

/* the sheet: the menu at three positions, and the games group */
const shots = [
  { title: 'JARVIS // МЕНЮ 1/5', items: apps, pos: 0, battery: 82, footer: 'тап: открыть   свайп: сердце' },
  { title: 'JARVIS // МЕНЮ 3/5', items: apps, pos: 2.0, battery: 82, footer: 'тап: открыть   свайп: сердце' },
  { title: 'JARVIS // МЕНЮ 5/5', items: apps, pos: 4.0, battery: 82, footer: 'тап: открыть   свайп: сердце' },
  { title: 'JARVIS // ИГРЫ 2/6', items: games, pos: 1.0, battery: 82, footer: 'тап: играть   свайп: назад' },
];
const S = 466, cols = 2;
const sheet = Buffer.alloc(cols * S * 3 * 2 * S);
shots.forEach((sh, i) => {
  const f = render(sh);
  const cx = (i % cols) * S, cy = Math.floor(i / cols) * S;
  f.copy(sheet, ((cy) * cols * S + cx) * 3, 0, S * S * 3);
  for (let y = 1; y < S; y++) f.copy(sheet, ((cy + y) * cols * S + cx) * 3, y * S * 3, (y + 1) * S * 3);
});
writePNG(process.argv[2] || 'menu.png', cols * S, 2 * S, sheet);
