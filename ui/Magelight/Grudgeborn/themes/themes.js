// Grudgeborn's themes: the look of the HUD and the menu. A theme is a folder beside this file holding menu.css and
// hud.css (and icons.js if it draws its own: GB_THEME_ICONS.<id> = { key: "svg path", ... }; a key it leaves out falls
// back to ../icons.js), plus one entry in GB_THEMES below; the first is the default. The player picks one in the
// menu's Settings tab (kept in GrudgebornUI.json) or with Grudgeborn.ini [UI] sTheme; the plugin tells the HUD with
// gbTheme("id").
//   stage:   the colour behind the menu's 3D figures (Phantasm paints it)
//   align:   the reputation glow behind the player's figure, grey to good or bad (r, g, b)
//   accent:  a notice's colour when its category has none
//   accents: data/notices.json's colours (lower case) as this theme draws them; a colour not listed is kept
window.GB_THEMES = [
  // After Nithog's Norden UI (Nexus 166086): charcoal glass, hairlines, Jost capitals, grey with red only for hatred.
  { id: "norden", label: "Norden", icons: false, stage: "#121212",
    align: { grey: [92, 92, 92], good: [155, 182, 198], bad: [238, 93, 93] },  // grey, steel, Norden's red
    accent: "#c4c4c4",
    accents: { "#d4b062": "#d9bf6a", "#cdbf9e": "#c4c4c4", "#8fa3b0": "#9bb6c6", "#a59e8c": "#9a9a9a", "#e2cfa8": "#ebebeb",
               "#c4584b": "#ee5d5d", "#d08a3c": "#e09a55", "#a9cad8": "#a9c4d2", "#e8836b": "#ff6b4e" } },
  { id: "dark", label: "Dark fantasy", icons: true, stage: "#090404",
    align: { grey: [88, 74, 68], good: [163, 179, 182], bad: [216, 64, 46] },  // iron, steel, blood
    accent: "#c9b8a0",
    accents: { "#d4b062": "#e8a596", "#cdbf9e": "#c9b8a0", "#8fa3b0": "#a3b3b6", "#a59e8c": "#a8988a", "#e2cfa8": "#e3d8c4",
               "#c4584b": "#d8402e", "#d08a3c": "#d9762e", "#a9cad8": "#a3b3b6", "#e8836b": "#ef6a52" } },
  { id: "classic", label: "Classic", icons: false, stage: "#0d1114",
    align: { grey: [92, 98, 106], good: [64, 140, 226], bad: [214, 52, 26] },
    accent: "#cdbf9e", accents: {} },
];
window.GB_THEME_ICONS = {};
window.GB_THEME = window.GB_THEMES[0];
// Loaded while the page is still being read, so every theme's icons are there before the page's own script runs.
window.GB_THEMES.forEach((t) => { if (t.icons) document.write(`<script src="themes/${t.id}/icons.js"><\/script>`); });

// icons.js's drawing, or the theme's own.
window.gbIcon = (k) => {
  const own = window.GB_THEME_ICONS[window.GB_THEME.id] || {};
  return `<svg viewBox="0 0 24 24"><path d="${own[k] || GB_ICONS[k] || own.mark || GB_ICONS.mark}"/></svg>`;
};
// A notice category's colour as the theme draws it.
window.gbAccent = (hex) => {
  const h = String(hex || "").toLowerCase();
  return /^#[0-9a-f]{6}$/.test(h) ? window.GB_THEME.accents[h] || h : window.GB_THEME.accent;
};
// Switch to theme `id` (an unknown one is the first): the stylesheet, and <html data-theme>. True if it changed.
window.gbApplyTheme = (id) => {
  const t = window.GB_THEMES.find((x) => x.id === id) || window.GB_THEMES[0];
  const link = document.getElementById("gbThemeCss");
  if (!link || link.dataset.on === t.id) return false;
  window.GB_THEME = t;
  link.href = `themes/${t.id}/${link.dataset.page}.css`;
  link.dataset.on = t.id;
  document.documentElement.dataset.theme = t.id;
  return true;
};
