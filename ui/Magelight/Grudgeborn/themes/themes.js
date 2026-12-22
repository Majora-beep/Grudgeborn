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
  // After EugeneUI's Edge UI (Nexus 130983): warm dark stone in a worn gold rim, a gold bar at the chosen row, Jost.
  { id: "edge", label: "Edge", icons: false, stage: "#141310",
    align: { grey: [98, 92, 74], good: [157, 185, 187], bad: [224, 101, 76] },  // stone, steel, ember
    accent: "#c6c2b6",
    accents: { "#d4b062": "#f6db85", "#cdbf9e": "#d8cfae", "#8fa3b0": "#9db9bb", "#a59e8c": "#a8a08a", "#e2cfa8": "#ece2b7",
               "#c4584b": "#e0654c", "#d08a3c": "#e39a4a", "#a9cad8": "#b3cccd", "#e8836b": "#ff7d5e" } },
  // After ChildofDragons' Nordic UI Remade (Nexus 204140): worn black, squared frets, plaited rules, pointed buttons, Federo.
  { id: "nordic", label: "Nordic", icons: false, stage: "#080a0a",
    align: { grey: [84, 92, 89], good: [143, 176, 189], bad: [217, 84, 74] },  // slate, ice, red
    accent: "#c0c5c2",
    accents: { "#d4b062": "#e3c887", "#cdbf9e": "#cdd1cf", "#8fa3b0": "#8fb0bd", "#a59e8c": "#959b98", "#e2cfa8": "#eceeed",
               "#c4584b": "#d9544a", "#d08a3c": "#d99a55", "#a9cad8": "#a5c3cf", "#e8836b": "#f0705f" } },
  // After Nithog's Oathvein UI (Nexus 160916): torn charcoal, blade scratches, dried blood behind what matters, Jost.
  { id: "oathvein", label: "Oathvein", icons: false, stage: "#0f0e0e",
    align: { grey: [92, 88, 87], good: [150, 170, 182], bad: [207, 74, 56] },  // ash, steel, blood
    accent: "#c4c0bf",
    accents: { "#d4b062": "#d8b65a", "#cdbf9e": "#cfc8c6", "#8fa3b0": "#96aab6", "#a59e8c": "#989392", "#e2cfa8": "#ebebeb",
               "#c4584b": "#d9553f", "#d08a3c": "#d58748", "#a9cad8": "#a9bcc7", "#e8836b": "#f06a52" } },
  // After Nithog's Vel'dun UI (Nexus 176230): Morrowind's ash-brown, bitten corners, bone hairlines, dim scrolls, Lato.
  { id: "veldun", label: "Vel'dun", icons: false, stage: "#161210",
    align: { grey: [100, 91, 78], good: [143, 176, 182], bad: [223, 110, 82] },  // ash, sea glass, ember
    accent: "#c4bcad",
    accents: { "#d4b062": "#dcb95c", "#cdbf9e": "#d6caa9", "#8fa3b0": "#8fb0b6", "#a59e8c": "#a4998a", "#e2cfa8": "#ebe6da",
               "#c4584b": "#df6e52", "#d08a3c": "#e0954c", "#a9cad8": "#a8c6ca", "#e8836b": "#f58566" } },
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
