// Grudgeborn's notice icons (data/notices.json "icon"), shared by hud.html and menu.html. Small line drawings on a
// 24x24 grid, stroked in the category's accent by the page's CSS.
const GB_ICONS = {
  skull: "M12 3c-4.4 0-7 3-7 6.6 0 2.3 1.1 3.6 2.4 4.4V17h9.2v-3c1.3-.8 2.4-2.1 2.4-4.4C19 6 16.4 3 12 3zM9 10.5h.01M15 10.5h.01M10 17v3M14 17v3",
  eye: "M2 12s3.6-6 10-6 10 6 10 6-3.6 6-10 6S2 12 2 12zM12 9.5a2.5 2.5 0 1 0 0 5 2.5 2.5 0 0 0 0-5z",
  brand: "M12 3c2 3 5 4.5 5 9a5 5 0 0 1-10 0c0-2 1-3.5 2-4.5.3 1.5 1 2.5 2 3 0-3 0-5 1-7.5z",
  crown: "M4 18h16M4 18 3 8l5 4 4-7 4 7 5-4-1 10",
  glass: "M7 3h10M7 21h10M8 3c0 5 8 5 8 9s-8 4-8 9M16 3c0 5-8 5-8 9",
  check: "M5 12.5l4.5 4.5L19 7",
  cross: "M6 6l12 12M18 6 6 18",
  flag: "M5 21V4M5 4h11l-2 4 2 4H5",
  tower: "M7 21V9l-1-3h12l-1 3v12M5 21h14M10 21v-4h4v4M6 6V3h2v2h3V3h2v2h3V3h2v3",
  sword: "M14.5 3H21v6.5L10 20.5 7.5 18M4 15.5 8.5 20M3 21l3-3",
  cart: "M3 7h13l-1.5 8H5.5L3 7zM16 9h3l2 4v2h-6M7 19a1.5 1.5 0 1 0 0 .01M17 19a1.5 1.5 0 1 0 0 .01",
  hands: "M3 13l4-4 3 1 3-3 3 3h3l2 3-6 6-3-2-3 2-6-6z",
  scales: "M12 3v18M7 21h10M5 7h14M5 7l-3 6a3 3 0 0 0 6 0L5 7zM19 7l-3 6a3 3 0 0 0 6 0l-3-6z",
  chevron: "M5 15l7-6 7 6M5 20l7-6 7 6M5 10l7-6 7 6",
  quill: "M20 3C10 4 6 10 5 19l2-1c1-4 3-7 7-9-3 3-4 5-5 8 6-1 10-6 11-14zM3 21l4-3",
  book: "M4 5a2 2 0 0 1 2-2h13v16H6a2 2 0 0 0-2 2V5zM4 19a2 2 0 0 1 2-2h13",
  hand: "M8 13V5a1.5 1.5 0 0 1 3 0v6M11 10V4a1.5 1.5 0 0 1 3 0v6M14 10V5a1.5 1.5 0 0 1 3 0v7c0 5-3 9-7 9-3 0-4-2-6-5l-1.5-3a1.5 1.5 0 0 1 2.6-1.5L8 14",
  dagger: "M12 2l2 4v9h-4V6l2-4zM8 15h8M12 15v4M10.5 21h3",
  star: "M12 3l2.6 5.6 6.1.7-4.5 4.2 1.2 6L12 16.6 6.6 19.5l1.2-6L3.3 9.3l6.1-.7L12 3z",
  coin: "M12 4a8 8 0 1 0 0 16 8 8 0 0 0 0-16zM9.5 9.5c0-1 1-1.8 2.5-1.8s2.5.8 2.5 1.8-1 1.5-2.5 1.8-2.5.9-2.5 1.9 1 1.8 2.5 1.8 2.5-.8 2.5-1.8M12 6.5v11",
  fang: "M4 5h16c0 3-1.5 5-3 5l-1.5 8-2-6h-3l-2 6L7 10c-1.5 0-3-2-3-5z",
  candle: "M12 3c1.5 1.5 1.5 3 0 4-1.5-1-1.5-2.5 0-4zM9 9h6v12H9zM6 21h12",
  scroll: "M7 4h11a2 2 0 0 1 0 4h-1v10a2 2 0 0 1-2 2H5a2 2 0 0 1 0-4h1V6a2 2 0 0 1 2-2zM5 16h10M9 9h5M9 12h5",
  ear: "M8 9a4 4 0 1 1 8 0c0 3-3 4-3 7a3 3 0 0 1-5 2M10.5 9a1.5 1.5 0 1 1 3 0c0 1-1 1.5-1.5 2.5",
  bone: "M7 5a2 2 0 1 0-2 2l12 12a2 2 0 1 0 2-2 2 2 0 1 0-2-2L5 5",
  mark: "M12 4l8 8-8 8-8-8 8-8z",
  defect: "M4 8h14l-3.5-3.5M20 16H6l3.5 3.5",
  repup: "M12 3L19 5.5V11C19 16 15.5 19.5 12 21C8.5 19.5 5 16 5 11V5.5ZM8.6 11L12 7.6L15.4 11M8.6 15L12 11.6L15.4 15",  // reputation gained: a shield with rank chevrons
  repdown: "M12 3L5 5.5V11C5 16 8.5 19.5 12 21L10.8 15L12.9 11.2L10.9 7.6L12 3M13.4 4L20.4 6.5V12C20.4 17 16.9 20.5 13.4 22L12.2 16L14.3 12.2L12.3 8.6L13.4 4",  // reputation lost: the shield split
};
function gbIcon(k) { return `<svg viewBox="0 0 24 24"><path d="${GB_ICONS[k] || GB_ICONS.mark}"/></svg>`; }
