/* numeric probes of the bake: what zone/colour lands at key points */
const m = await import('./reactor.mjs');
const { bake, SCR } = m;
const { rgb, zone } = bake();
const probe = (x, y, what) => {
  const p = y * SCR + x, i = p * 3;
  console.log(String(x).padStart(3) + ',' + String(y).padStart(3) + ' ' + what.padEnd(28),
    'zone=' + String(zone[p]).padStart(2), 'rgb=(' + Math.round(rgb[i]) + ',' + Math.round(rgb[i + 1]) + ',' + Math.round(rgb[i + 2]) + ')');
};
probe(233, 233, 'center (expect CORE 18)');
probe(233, 284, 'just above core apex (CORE)');
probe(233, 296, 'below core apex, on disc (BACK 19)');
probe(233, 350, 'plasma? below core on axis (PLASMA 16?)');
probe(233, 380, 'frame near bottom apex (FRAME 14)');
probe(233, 398, 'frame outer edge bottom');
probe(120, 180, 'upper-left area');
probe(150, 210, 'upper-left inner');
probe(100, 175, 'upper-left frame edge?');
probe(346, 210, 'upper-right inner');
probe(366, 175, 'upper-right frame edge?');
probe(233, 130, 'above triangle: black gap');
probe(233, 210, 'bulb ring top (BULB 17 at r82..90?)');
probe(300, 250, 'disc groove area r~68');
probe(233, 60, 'ring band top (RING 1)');
probe(233, 36, 'slot at 12 oclock? (270deg, SLOT 9)');
probe(233, 404, 'slot at bottom? no, slot at 90deg r210: y=233+210=443');
probe(233, 443, 'slot at 6 oclock (SLOT 0, corner)');
probe(52, 129, 'slot at 210deg corner: x=233+cos210*210, y=233+sin210*210');
