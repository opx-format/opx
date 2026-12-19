export interface NavigationPanel {
  on(action: "fit" | "reset" | "top" | "front" | "side" | "screenshot", callback: () => void): void;
}

export function createNavigationPanel(panel: HTMLElement): NavigationPanel {
  const heading = panel.querySelector("h2");
  panel.innerHTML = "";
  if (heading) panel.append(heading);
  const callbacks = new Map<string, Array<() => void>>();
  const help = document.createElement("p");
  help.className = "muted compact";
  help.textContent = "Mouse drag rotates, wheel zooms, Shift/right-drag pans. Keys: F fit, R reset, W/A/S/D fly.";
  panel.append(help);
  for (const [action, label, testid] of [
    ["fit", "Fit dataset", "nav-fit"],
    ["reset", "Reset", "nav-reset"],
    ["top", "Top", "nav-top"],
    ["front", "Front", "nav-front"],
    ["side", "Side", "nav-side"],
    ["screenshot", "PNG", "export-png"]
  ] as const) {
    const button = document.createElement("button");
    button.type = "button";
    button.className = "button";
    button.dataset.testid = testid;
    button.textContent = label;
    button.addEventListener("click", () => callbacks.get(action)?.forEach((callback) => callback()));
    panel.append(button);
  }
  return {
    on(action: "fit" | "reset" | "top" | "front" | "side" | "screenshot", callback: () => void): void {
      const list = callbacks.get(action) ?? [];
      list.push(callback);
      callbacks.set(action, list);
    }
  };
}
