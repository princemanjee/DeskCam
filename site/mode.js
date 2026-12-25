// Light, Dark, Hybrid or System, remembered in this browser only. Loaded in the head, so that a page
// never shows in the wrong mode first. Without this script the page follows the computer.
(() => {
  const key = "deskcam-mode";
  const modes = ["light", "dark", "hybrid", "system"];
  const root = document.documentElement;

  const read = () => {
    try {
      const mode = localStorage.getItem(key);
      return modes.includes(mode) ? mode : "system";
    } catch {
      return "system"; // storage is blocked: the switch still works, for this page
    }
  };
  const show = (mode) => {
    root.dataset.mode = mode;
    for (const input of document.querySelectorAll('input[name="mode"]')) input.checked = input.value === mode;
  };

  root.classList.add("js");
  show(read());

  document.addEventListener("DOMContentLoaded", () => {
    show(root.dataset.mode);
    document.addEventListener("change", (event) => {
      if (event.target.name !== "mode") return;
      show(event.target.value);
      try {
        localStorage.setItem(key, event.target.value);
      } catch {}
    });
  });
  // Back and forward can bring a page from before the mode was changed; so can another tab.
  addEventListener("pageshow", (event) => event.persisted && show(read()));
  addEventListener("storage", (event) => event.key === key && show(read()));
})();
