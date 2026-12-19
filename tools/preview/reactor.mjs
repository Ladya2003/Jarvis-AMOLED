/* Arc reactor design preview: the same math that will be ported to ui/reactor.c.
   Renders the baked static frame + animation states into a contact sheet PNG.
   Run: node reactor.mjs [out.png]                                     */
import zlib from 'node:zlib';
import fs from 'node:fs';

const SCR = 466;                 // the round screen: the panel is 466x466, the glass is a circle r=233
const CX = SCR / 2, CY = SCR / 2;

/* ---------- geometry knobs (tune here, mirror in reactor.c) ---------- */
const R_OUT = 229;               // housing outer radius
const R_IN = 192;                // housing inner radius (the ring band)
const TRI_R = 166;               // triangle vertices at this radius, pointing down
const FRAME_W = 10;               // triangle frame half-width
const DISC_R = 100;              // the dark central disc
const GROOVE1 = 70, GROOVE2 = 86;// faint circles on the disc
const SPOKE_W = 15;              // radial spokes
const CORE_R = 52;               // the core triangle's vertices
const BULB_R = 82;               // bulbs sit on this circle
const BULB_D = 16;               // bulb dot diameter
const SLOTS = 12;                // windows in the housing; the ones at the corners are bigger
const SLOT_R = (R_IN + R_OUT) / 2;
const SLOT_STEP = 360 / SLOTS;

const TRI_A = [90, 210, 330];    // triangle vertex angles, y down: 90 = the bottom apex

/* ---------- palette ---------- */
const C_BG = [0, 0, 0];
const METAL_HI = [70, 110, 140];  // rim light on the metal
const METAL = [22, 42, 60];
const METAL_DK = [10, 20, 32];
const WHITE = [255, 255, 255];
const CORE_HI = [225, 246, 255];
const CYAN = [50, 196, 255];
const BLUE = [0, 90, 220];
const DEEP = [0, 45, 120];

/* zones: what animates together */
const Z = { BG: 0, RING: 1, SLOT0: 2, FRAME: 14, SPOKE: 15, PLASMA: 16, BULB: 17, CORE: 18, BACK: 19, GLOW: 20 };

const clamp = (v, a, b) => v < a ? a : v > b ? b : v;
const smooth = d => clamp(0.5 - d, 0, 1); // AA coverage from a signed distance (1 px)
const mix = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];

/* signed distance to a rounded rect */
function rbox(px, py, hw, hh, r) {
  const qx = Math.abs(px) - hw + r, qy = Math.abs(py) - hh + r;
  const ox = Math.max(qx, 0), oy = Math.max(qy, 0);
  return Math.hypot(ox, oy) + Math.min(Math.max(qx, qy), 0) - r;
}

/* exact SDF of a triangle, IQ */
function sdTri(px, py, ax, ay, bx, by, cx, cy) {
  const e0x = bx - ax, e0y = by - ay, e1x = cx - bx, e1y = cy - by, e2x = ax - cx, e2y = ay - cy;
  const vx = px - ax, vy = py - ay, ux = px - bx, uy = py - by, wx = px - cx, wy = py - cy;
  const g0 = clamp((vx * e0x + vy * e0y) / (e0x * e0x + e0y * e0y), 0, 1);
  const g1 = clamp((ux * e1x + uy * e1y) / (e1x * e1x + e1y * e1y), 0, 1);
  const g2 = clamp((wx * e2x + wy * e2y) / (e2x * e2x + e2y * e2y), 0, 1);
  return Math.sqrt(Math.min(
    (vx - e0x * g0) ** 2 + (vy - e0y * g0) ** 2,
    (ux - e1x * g1) ** 2 + (uy - e1y * g1) ** 2,
    (wx - e2x * g2) ** 2 + (wy - e2y * g2) ** 2));
}
const triInside = (px, py, ax, ay, bx, by, cx, cy) =>
  (bx - ax) * (py - ay) - (by - ay) * (px - ax) >= 0 &&
  (cx - bx) * (py - by) - (cy - by) * (px - bx) >= 0 &&
  (ax - cx) * (py - cy) - (ay - cy) * (px - cx) >= 0;

const rad = a => a * Math.PI / 180;
function triPts(r) { return TRI_A.map(a => [Math.cos(rad(a)) * r, Math.sin(rad(a)) * r]); } /* relative to the centre */

/* ---------- the bake: geometry + glow into a lit frame and a zone map ---------- */
function bake() {
  const N = SCR * SCR;
  const rgb = new Float32Array(N * 3);
  const zone = new Uint8Array(N);
  const emit = new Float32Array(N);

  const T = triPts(TRI_R);            // frame centreline
  const Ti = triPts(TRI_R - FRAME_W); // inner edge of the frame
  const To = triPts(TRI_R + FRAME_W); // outer edge
  const C3 = triPts(CORE_R);
  const insideT = (x, y) => triInside(x, y, T[0][0], T[0][1], T[1][0], T[1][1], T[2][0], T[2][1]);

  /* which slots sit at the triangle corners: 90, 210, 330 */
  const isCorner = new Array(SLOTS).fill(false);
  for (let k = 0; k < SLOTS; k++) {
    const a = TRI_A[0] + k * SLOT_STEP;
    for (const t of TRI_A) { const dd = Math.abs(((a - t) % 360 + 360) % 360); if (Math.min(dd, 360 - dd) < 1) isCorner[k] = true; }
  }

  for (let y = 0; y < SCR; y++) {
    for (let x = 0; x < SCR; x++) {
      const px = x + 0.5 - CX, py = y + 0.5 - CY;
      const rr = Math.hypot(px, py);
      let col = C_BG, z = Z.BG, e = 0;

      if (rr <= R_OUT + 1) {
        /* --- 1. housing ring --- */
        if (rr >= R_IN - 1) {
          const t = (rr - R_IN) / (R_OUT - R_IN);          // 0 inner .. 1 outer
          const shade = 1 - t * 0.55;
          col = [METAL[0] * shade + METAL_DK[0] * t * 0.55, METAL[1] * shade + METAL_DK[1] * t * 0.55,
                 METAL[2] * shade + METAL_DK[2] * t * 0.55];
          const rim1 = clamp(1 - Math.abs(rr - (R_OUT - 2.5)) * 1.0, 0, 1) * 0.35; // light rims on the metal
          const rim2 = clamp(1 - Math.abs(rr - (R_IN + 2.5)) * 1.0, 0, 1) * 0.22;
          const angm = Math.atan2(py, px) * 57.2958;      // a lit bezel: brighter toward the top-left
          const lit = 0.82 + 0.18 * (0.5 + 0.5 * Math.cos((angm + 135) * Math.PI / 180));
          col = [col[0] * lit, col[1] * lit, col[2] * lit];
          const rk = (rim1 + rim2) * 0.30;
          col = mix(col, METAL_HI, rk);
          z = Z.RING;
        }

        /* --- 2. the 12 windows; the three at the corners are bigger --- */
        const ang = Math.atan2(py, px) * 180 / Math.PI;
        for (let k = 0; k < SLOTS; k++) {
          const a = TRI_A[0] + k * SLOT_STEP;
          let da = ((a - ang) % 360 + 360) % 360; da = Math.min(da, 360 - da);
          if (da > 26) continue;
          const ca = rad(a), tx = Math.cos(ca), ty = Math.sin(ca);
          const lx = px - tx * SLOT_R, ly = py - ty * SLOT_R;
          const rx = lx * ty - ly * tx, ry = lx * tx + ly * ty; // tangent / radial
          const hw = isCorner[k] ? 27 : 20, hh = isCorner[k] ? 17 : 12, sr = isCorner[k] ? 8 : 6;
          const d = rbox(rx, ry, hw, hh, sr);
          if (d < 1.5) {
            const cov = clamp(0.5 - d * 0.75, 0, 1);
            const inner = clamp(0.5 - d * 0.12, 0, 1);
            const w = 0.40 + 0.60 * inner;
            const s = [CYAN[0] * w + 46 * inner, CYAN[1] * w + 84 * inner, CYAN[2] * w + 96 * inner];
            col = mix(col, s, cov); if (cov > 0.3) { z = Z.SLOT0 + k; e = Math.max(e, 0.5 + 0.5 * inner); }
          }
        }

        /* --- 3. triangle frame --- */
        {
          const inO = triInside(px, py, To[0][0], To[0][1], To[1][0], To[1][1], To[2][0], To[2][1]);
          const inI = triInside(px, py, Ti[0][0], Ti[0][1], Ti[1][0], Ti[1][1], Ti[2][0], Ti[2][1]);
          const dT = sdTri(px, py, To[0][0], To[0][1], To[1][0], To[1][1], To[2][0], To[2][1]);
          const cov = inO && !inI ? 1 : inI ? 0 : smooth(dT);
          if (cov > 0) {
            col = mix(col, [METAL[0] + 16, METAL[1] + 26, METAL[2] + 34], cov); z = Z.FRAME;
            /* plasma bleeds onto the frame's inner edge */
            const dI = sdTri(px, py, Ti[0][0], Ti[0][1], Ti[1][0], Ti[1][1], Ti[2][0], Ti[2][1]);
            const rim = clamp(1 - dI * 0.30, 0, 1) * 0.30;
            col = mix(col, [36, 120, 170], rim * cov);
          }
        }

        /* --- 4. the dark central disc --- */
        if (rr < DISC_R + 1) {
          const cov = smooth(rr - DISC_R);
          const t = clamp(rr / DISC_R, 0, 1);
          let m = 9 + 13 * (1 - t), mg = 18 + 22 * (1 - t), mb = 30 + 34 * (1 - t);
          const groove = g => clamp(1 - Math.abs(rr - g) * 1.3, 0, 1) * 0.45;
          const gk = groove(GROOVE1) + groove(GROOVE2);
          m *= 1 - gk * 0.4; mg *= 1 - gk * 0.4; mb *= 1 - gk * 0.4;
          col = mix(col, [m, mg, mb], cov); if (cov > 0.3) { z = Z.BACK; e = Math.max(e, 0.04); }
        }

        /* --- 5. spokes: the disc edge out to the vertices --- */
        for (let s = 0; s < 3; s++) {
          const a = rad(TRI_A[s]), ca = Math.cos(a), sa = Math.sin(a);
          const lx = px - ca * DISC_R, ly = py - sa * DISC_R;
          const along = lx * ca + ly * sa;         // 0 at the disc edge, growing toward the vertex
          if (along < -1 || along > TRI_R - DISC_R + 2) continue;
          const across = lx * -sa + ly * ca;
          const d = Math.abs(across) - SPOKE_W / 2;
          if (d < 0.8) {
            const cov = smooth(d);
            col = mix(col, [METAL[0] + 10, METAL[1] + 17, METAL[2] + 25], cov);
            /* a thin cyan rim from the plasma on either side */
            const rim = clamp(1 - Math.abs(d) * 0.45, 0, 1) * 0.35;
            col = mix(col, [40, 130, 180], rim * cov);
            if (cov > 0.3) { z = Z.SPOKE; e = Math.max(e, 0.06); }
          }
        }

        /* --- 6. plasma: the triangle's wedges, outside the disc; the spokes sit on top --- */
        if (z !== Z.SPOKE && triInside(px, py, Ti[0][0], Ti[0][1], Ti[1][0], Ti[1][1], Ti[2][0], Ti[2][1]) && rr > DISC_R - 1) {
          const cov = clamp(rr - DISC_R + 0.5, 0, 1); /* AA against the disc edge */
          if (cov > 0) {
            const k = clamp((rr - DISC_R) / (TRI_R - FRAME_W - DISC_R), 0, 1);  // 0 at the disc .. 1 at the frame
            const b = Math.pow(1 - k, 1.9) * 1.05 + 0.05;
            let pc = mix(mix(CYAN, CORE_HI, clamp(b * 0.9, 0, 1)), DEEP, clamp((k - 0.45) / 0.55, 0, 1) * 0.5);
            col = mix(col, pc, cov); z = Z.PLASMA; e = Math.max(e, 0.22 + 0.6 * b);
          }
        }

        /* --- 7. bulbs on the disc --- */
        for (let k = 0; k < 6; k++) {
          const a = rad(TRI_A[0] + 15 + k * 60);
          const d = Math.hypot(px - Math.cos(a) * BULB_R, py - Math.sin(a) * BULB_R) - BULB_D / 2;
          if (d < 0.8) {
            const cov = smooth(d);
            const inner = clamp(0.5 - d * 0.22, 0, 1);
            col = mix(col, mix(CYAN, WHITE, inner * inner), cov);
            if (cov > 0.3) { z = Z.BULB; e = Math.max(e, 1); }
          }
        }

        /* --- 8. the core --- */
        {
          const dc = sdTri(px, py, C3[0][0], C3[0][1], C3[1][0], C3[1][1], C3[2][0], C3[2][1]);
          const inCore = triInside(px, py, C3[0][0], C3[0][1], C3[1][0], C3[1][1], C3[2][0], C3[2][1]);
          if (inCore || dc < 1.2) {
            const cov = inCore ? 1 : smooth(dc);
            const inner = clamp(0.5 - dc * 0.035, 0, 1);
            col = mix(col, mix(CORE_HI, WHITE, inner), cov);
            if (cov > 0.5) { z = Z.CORE; e = Math.max(e, 1.25); }
          }
        }
      }
      const i = (y * SCR + x) * 3;
      rgb[i] = clamp(col[0], 0, 255); rgb[i + 1] = clamp(col[1], 0, 255); rgb[i + 2] = clamp(col[2], 0, 255);
      zone[y * SCR + x] = z;
      emit[y * SCR + x] = e;
    }
  }

  /* bloom: two box blurs of the emission, added tinted */
  const blur = boxBlur(boxBlur(emit, 12), 8);
  for (let p = 0; p < N; p++) {
    const g = blur[p] * 0.85;
    if (g > 0.01) {
      const i = p * 3;
      rgb[i] = clamp(rgb[i] + g * 145, 0, 255);
      rgb[i + 1] = clamp(rgb[i + 1] + g * 195, 0, 255);
      rgb[i + 2] = clamp(rgb[i + 2] + g * 255, 0, 255);
      if (zone[p] === Z.BG) zone[p] = Z.GLOW;
    }
  }
  return { rgb, zone, emit };
}

function boxBlur(src, r) {
  const tmp = new Float32Array(SCR * SCR), out = new Float32Array(SCR * SCR);
  for (let y = 0; y < SCR; y++) {
    let acc = 0;
    for (let x = -r; x <= r; x++) acc += src[y * SCR + clamp(x, 0, SCR - 1)];
    for (let x = 0; x < SCR; x++) {
      tmp[y * SCR + x] = acc / (2 * r + 1);
      acc += src[y * SCR + clamp(x + r + 1, 0, SCR - 1)] - src[y * SCR + clamp(x - r, 0, SCR - 1)];
    }
  }
  for (let x = 0; x < SCR; x++) {
    let acc = 0;
    for (let y = -r; y <= r; y++) acc += tmp[clamp(y, 0, SCR - 1) * SCR + x];
    for (let y = 0; y < SCR; y++) {
      out[y * SCR + x] = acc / (2 * r + 1);
      acc += tmp[clamp(y + r + 1, 0, SCR - 1) * SCR + x] - tmp[clamp(y - r, 0, SCR - 1) * SCR + x];
    }
  }
  return out;
}

/* ---------- zone levels: what each zone does at a moment ---------- */
function heartbeat(t) {
  const T = 0.95;
  const p = ((t % T) + T) % T;
  let v = 0;
  if (p < 0.05) v = p / 0.05;
  else if (p < 0.20) v = 1 - (p - 0.05) / 0.15 * 0.55;
  else if (p < 0.26) v = 0.45 + (p - 0.20) / 0.06 * 0.35;
  else if (p < 0.55) v = 0.80 - (p - 0.26) / 0.29 * 0.45;
  else v = 0.35;
  return v;
}

function levels(t, opts = {}) {
  const hb = heartbeat(t);
  const surge = opts.surge || 0;
  const dim = opts.dim ? 0.24 : 1;
  const L = new Float32Array(21);
  L[Z.RING] = 0.80 + hb * 0.20;
  L[Z.FRAME] = 0.85 + hb * 0.15;
  L[Z.SPOKE] = 0.80 + hb * 0.20;
  L[Z.PLASMA] = 0.30 + hb * 0.62;
  L[Z.BULB] = 0.45 + heartbeat(t - 0.03) * 0.65;
  L[Z.BACK] = 0.75 + hb * 0.25;
  L[Z.CORE] = 0.38 + heartbeat(t + 0.01) * 0.80;
  L[Z.GLOW] = 0.36 + hb * 0.62;
  const T = 0.95;
  for (let k = 0; k < SLOTS; k++) {       // the chase: each window peaks a little after the last
    const ph = ((t - k * (T / SLOTS)) % T + T) % T;
    L[Z.SLOT0 + k] = ph < 0.10 ? 0.62 + Math.sin(ph / 0.10 * Math.PI) * 0.36 : 0.62;
  }
  if (surge > 0) for (let i = 1; i < 21; i++) L[i] = Math.min(1.35, L[i] + surge * 0.55);
  for (let i = 1; i < 21; i++) L[i] = Math.max(0, Math.min(1.35, L[i])) * dim;
  return L;
}

/* compose one frame: lit * level, with optional surge overlays */
function frame(baked, L, opts = {}) {
  const { rgb, zone } = baked;
  const out = Buffer.alloc(SCR * SCR * 3);
  for (let p = 0; p < SCR * SCR; p++) {
    const lv = L[zone[p]];
    const i = p * 3;
    out[i] = clamp(rgb[i] * lv, 0, 255);
    out[i + 1] = clamp(rgb[i + 1] * lv, 0, 255);
    out[i + 2] = clamp(rgb[i + 2] * lv, 0, 255);
  }
  if (opts.flare) {                        // the core flashes, a compact disc
    const R = 38 + opts.flare * 30, fade = clamp(1 - opts.flare, 0, 1);
    for (let y = 0; y < SCR; y++) {
      const dy = y + 0.5 - CY;
      if (Math.abs(dy) > R + 2) continue;
      for (let x = 0; x < SCR; x++) {
        const d = Math.hypot(x + 0.5 - CX, dy) - R;
        if (d < 1.5) {
          const o = (y * SCR + x) * 3;
          const a = clamp(0.5 - d * 0.5, 0, 1) * fade * 0.85;
          out[o] += (255 - out[o]) * a; out[o + 1] += (255 - out[o + 1]) * a; out[o + 2] += (255 - out[o + 2]) * a;
        }
      }
    }
  }
  if (opts.wave) {                         // a shockwave ring running out to the housing
    const R = 58 + opts.wave * 190, fade = (1 - opts.wave) ** 1.4;
    for (let y = 0; y < SCR; y++) {
      const dy = y + 0.5 - CY;
      if (Math.abs(dy) > R + 14) continue;
      for (let x = 0; x < SCR; x++) {
        const d = Math.abs(Math.hypot(x + 0.5 - CX, dy) - R) - 6;
        if (d < 1.5) {
          const o = (y * SCR + x) * 3;
          const a = clamp(0.5 - d * 0.4, 0, 1) * fade * 0.85;
          out[o] += (205 - out[o]) * a; out[o + 1] += (240 - out[o + 1]) * a; out[o + 2] += (255 - out[o + 2]) * a;
        }
      }
    }
  }
  return out;
}

/* ---------- PNG out ---------- */
function crc32(buf) {
  let c, table = crc32.table;
  if (!table) {
    table = crc32.table = new Int32Array(256);
    for (let n = 0; n < 256; n++) { c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; table[n] = c; }
  }
  c = -1;
  for (let i = 0; i < buf.length; i++) c = table[(c ^ buf[i]) & 255] ^ (c >>> 8);
  return (c ^ -1) >>> 0;
}
function chunk(type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const t = Buffer.from(type); const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(Buffer.concat([t, data])));
  return Buffer.concat([len, t, data, crc]);
}
function writePNG(path, w, h, rgb24) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) {
    raw[y * (w * 3 + 1)] = 0;
    rgb24.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4);
  ihdr[8] = 8; ihdr[9] = 2;
  const png = Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
    chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]);
  fs.writeFileSync(path, png);
  console.log(path, w + 'x' + h);
}

/* ---------- contact sheet: 4 big shots ---------- */
import { pathToFileURL } from 'node:url';

export { bake, frame, levels, SCR, Z, TRI_A, SLOTS };

function main() {
const out = process.argv[2] || 'reactor.png';
const baked = bake();

/* zone map: each zone in a flat colour, to check the geometry alone */
const ZC = { 0: [0, 0, 0], 1: [90, 90, 90], 14: [220, 220, 60], 15: [255, 0, 255], 16: [0, 230, 0],
             17: [255, 60, 60], 18: [60, 60, 255], 19: [120, 70, 30], 20: [0, 70, 90] };
const zmap = Buffer.alloc(SCR * SCR * 3);
for (let p = 0; p < SCR * SCR; p++) {
  const z = baked.zone[p], c = ZC[z] || (z >= 2 && z < 14 ? [255, 255, 255] : [0, 0, 0]);
  zmap[p * 3] = c[0]; zmap[p * 3 + 1] = c[1]; zmap[p * 3 + 2] = c[2];
}
writePNG('zones.png', SCR, SCR, zmap);

const S = 466;                          // 1:1 device pixels
const shots = [
  { t: 0.10, label: 'beat' },                                   // peak of the pulse
  { t: 0.70, label: 'rest' },                                  // between beats
  { t: 0.10, surge: 1.0, flare: 0.2, wave: 0.45, label: 'surge' },
  { t: 0.10, dim: true, label: 'dim' },
];
const COLS = 2, rows = 2;
const sheet = Buffer.alloc(COLS * S * 3 * rows * S);
shots.forEach((sh, i) => {
  const f = frame(baked, levels(sh.t, sh), sh);
  const cx = (i % COLS) * S, cy = Math.floor(i / COLS) * S;
  for (let y = 0; y < S; y++) for (let x = 0; x < S; x++) {
    const r = Math.hypot(x + 0.5 - S / 2, y + 0.5 - S / 2);
    const on = r <= 233;
    const s = (y * SCR + x) * 3, d = ((cy + y) * COLS * S + cx + x) * 3;
    sheet[d] = on ? f[s] : 12; sheet[d + 1] = on ? f[s + 1] : 12; sheet[d + 2] = on ? f[s + 2] : 14;
  }
});
writePNG(out, COLS * S, rows * S, sheet);
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) main();
