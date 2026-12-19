const { app, BrowserWindow, Menu, dialog, ipcMain, shell } = require("electron");
const fs = require("node:fs/promises");
const path = require("node:path");
const crypto = require("node:crypto");

const openFiles = new Map();
let mainWindow = null;
let pendingOpenPath = null;
const desktopSmokeTest = process.argv.includes("--desktop-smoke");
const desktopSmokeResultPath = parseArgumentValue(process.argv, "--desktop-smoke-result");
const desktopSmokeTimeoutMs = 60_000;

app.commandLine.appendSwitch("enable-unsafe-webgpu");
app.commandLine.appendSwitch("ignore-gpu-blocklist");

function distIndexPath() {
  return path.join(__dirname, "..", "dist", "index.html");
}

function createWindow(renderer = "webgpu") {
  const window = new BrowserWindow({
    width: 1440,
    height: 960,
    minWidth: 1100,
    minHeight: 720,
    title: "OPX Viewer",
    show: !desktopSmokeTest,
    backgroundColor: "#111318",
    webPreferences: {
      contextIsolation: true,
      nodeIntegration: false,
      preload: path.join(__dirname, "preload.cjs")
    }
  });

  mainWindow = window;
  loadViewer(window, renderer);
  if (desktopSmokeTest) {
    runDesktopSmokeTest(window, pendingOpenPath !== null);
  }
  window.on("closed", () => {
    if (mainWindow === window) {
      mainWindow = null;
    }
    closeAllOpenFiles().catch(() => {});
  });
  return window;
}

function runDesktopSmokeTest(window, expectDataset) {
  window.webContents.once("did-finish-load", () => {
    const deadline = Date.now() + desktopSmokeTimeoutMs;
    const poll = async () => {
      if (window.isDestroyed()) {
        return;
      }
      try {
        const status = await window.webContents.executeJavaScript(
          "document.querySelector('[data-testid=\"status\"]')?.textContent ?? ''"
        );
        const ready = expectDataset ? status.startsWith("Loaded ") : /ready/i.test(status);
        const failed = /failed|unsupported|invalid|truncated|not available/i.test(status);
        if (ready) {
          await finishDesktopSmoke(0, status);
          return;
        }
        if (failed) {
          await finishDesktopSmoke(1, status);
          return;
        }
        if (Date.now() >= deadline) {
          await finishDesktopSmoke(1, `Timed out. Last status: ${status}`);
          return;
        }
      } catch (error) {
        await finishDesktopSmoke(1, error instanceof Error ? error.message : String(error));
        return;
      }
      setTimeout(poll, 250);
    };
    poll();
  });
}

async function finishDesktopSmoke(exitCode, status) {
  const prefix = exitCode === 0 ? "OPX desktop smoke passed" : "OPX desktop smoke failed";
  const message = `${prefix}: ${status}`;
  if (desktopSmokeResultPath) {
    await fs.mkdir(path.dirname(desktopSmokeResultPath), { recursive: true });
    await fs.writeFile(
      desktopSmokeResultPath,
      `${JSON.stringify({ passed: exitCode === 0, status }, null, 2)}\n`,
      "utf8"
    );
  }
  if (exitCode === 0) {
    console.log(message);
  } else {
    console.error(message);
  }
  app.exit(exitCode);
}

function loadViewer(window, renderer) {
  window.loadFile(distIndexPath(), {
    query: {
      desktop: "1",
      renderer
    }
  });
}

async function createDesktopFileDescriptor(filePath) {
  const handle = await fs.open(filePath, "r");
  const stat = await handle.stat();
  if (!stat.isFile()) {
    await handle.close();
    throw new Error("Selected path is not a file.");
  }
  const id = crypto.randomUUID();
  openFiles.set(id, { handle, path: filePath, size: stat.size });
  return {
    id,
    name: path.basename(filePath),
    path: filePath,
    size: stat.size
  };
}

async function openOpxFileForWindow(window) {
  const result = await dialog.showOpenDialog(window, {
    title: "Open OPX dataset",
    properties: ["openFile"],
    filters: [
      { name: "OPX datasets", extensions: ["opx"] },
      { name: "All files", extensions: ["*"] }
    ]
  });
  if (result.canceled || result.filePaths.length === 0) {
    return;
  }
  try {
    const descriptor = await createDesktopFileDescriptor(result.filePaths[0]);
    window.webContents.send("opx-desktop-open-file", descriptor);
  } catch (error) {
    dialog.showErrorBox("Unable to open OPX file", error instanceof Error ? error.message : String(error));
  }
}

async function openOpxPathForWindow(window, filePath) {
  try {
    const descriptor = await createDesktopFileDescriptor(filePath);
    if (window.webContents.isLoading()) {
      window.webContents.once("did-finish-load", () => {
        window.webContents.send("opx-desktop-open-file", descriptor);
      });
    } else {
      window.webContents.send("opx-desktop-open-file", descriptor);
    }
  } catch (error) {
    const message = error instanceof Error ? error.message : String(error);
    if (desktopSmokeTest) {
      await finishDesktopSmoke(1, `Unable to open dataset: ${message}`);
      return;
    }
    dialog.showErrorBox("Unable to open OPX file", message);
  }
}

function parseArgumentValue(argv, option) {
  const index = argv.indexOf(option);
  if (index < 0 || index + 1 >= argv.length) {
    return null;
  }
  return path.resolve(argv[index + 1]);
}

function parseOpenPath(argv) {
  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === "--open" && i + 1 < argv.length) {
      return path.resolve(argv[i + 1]);
    }
    if (!arg.startsWith("-") && arg.toLowerCase().endsWith(".opx")) {
      return path.resolve(arg);
    }
  }
  return null;
}

function openInitialPathWhenReady(window) {
  if (!pendingOpenPath) {
    return;
  }
  const filePath = pendingOpenPath;
  pendingOpenPath = null;
  openOpxPathForWindow(window, filePath).catch((error) => {
    dialog.showErrorBox("Unable to open OPX file", error instanceof Error ? error.message : String(error));
  });
}

function buildMenu(window) {
  const template = [
    {
      label: "File",
      submenu: [
        {
          label: "Open OPX...",
          accelerator: "Ctrl+O",
          click: () => openOpxFileForWindow(window)
        },
        { type: "separator" },
        {
          label: "Exit",
          role: "quit"
        }
      ]
    },
    {
      label: "View",
      submenu: [
        {
          label: "Use Software Renderer",
          click: () => loadViewer(window, "software")
        },
        {
          label: "Use WebGPU Renderer",
          click: () => loadViewer(window, "webgpu")
        },
        { type: "separator" },
        { role: "reload" },
        { role: "togglefullscreen" },
        { type: "separator" },
        { role: "resetZoom" },
        { role: "zoomIn" },
        { role: "zoomOut" },
        { type: "separator" },
        { role: "toggleDevTools" }
      ]
    },
    {
      label: "Help",
      submenu: [
        {
          label: "OPX on GitHub",
          click: () => shell.openExternal("https://github.com/opx-format/opx")
        }
      ]
    }
  ];
  Menu.setApplicationMenu(Menu.buildFromTemplate(template));
}

async function closeAllOpenFiles() {
  const entries = Array.from(openFiles.values());
  openFiles.clear();
  await Promise.allSettled(entries.map((entry) => entry.handle.close()));
}

ipcMain.handle("opx-desktop-read-range", async (_event, fileId, offset, size) => {
  const entry = openFiles.get(fileId);
  if (!entry) {
    throw new Error("OPX file handle is no longer available.");
  }
  if (!Number.isSafeInteger(offset) || !Number.isSafeInteger(size) || offset < 0 || size < 0) {
    throw new Error("OPX range read offset and size must be non-negative safe integers.");
  }
  if (offset + size > entry.size) {
    throw new Error(`OPX range read ${offset}:${size} exceeds file size ${entry.size}.`);
  }
  const buffer = Buffer.alloc(size);
  const { bytesRead } = await entry.handle.read(buffer, 0, size, offset);
  if (bytesRead !== size) {
    throw new Error(`Short OPX range read at ${offset}; expected ${size} bytes, got ${bytesRead}.`);
  }
  return buffer;
});

ipcMain.handle("opx-desktop-close-file", async (_event, fileId) => {
  const entry = openFiles.get(fileId);
  if (!entry) return;
  openFiles.delete(fileId);
  await entry.handle.close();
});

const singleInstanceLock = app.requestSingleInstanceLock();
if (!singleInstanceLock) {
  app.quit();
}

app.on("second-instance", (_event, argv) => {
  const filePath = parseOpenPath(argv);
  if (mainWindow) {
    if (mainWindow.isMinimized()) {
      mainWindow.restore();
    }
    mainWindow.focus();
    if (filePath) {
      openOpxPathForWindow(mainWindow, filePath).catch((error) => {
        dialog.showErrorBox("Unable to open OPX file", error instanceof Error ? error.message : String(error));
      });
    }
  } else if (filePath) {
    pendingOpenPath = filePath;
  }
});

app.on("open-file", (event, filePath) => {
  event.preventDefault();
  if (mainWindow) {
    openOpxPathForWindow(mainWindow, filePath).catch((error) => {
      dialog.showErrorBox("Unable to open OPX file", error instanceof Error ? error.message : String(error));
    });
  } else {
    pendingOpenPath = filePath;
  }
});

pendingOpenPath = parseOpenPath(process.argv);

app.whenReady().then(() => {
  const window = createWindow(desktopSmokeTest ? "software" : "webgpu");
  buildMenu(window);
  openInitialPathWhenReady(window);
  app.on("activate", () => {
    if (BrowserWindow.getAllWindows().length === 0) {
      const activatedWindow = createWindow();
      buildMenu(activatedWindow);
      openInitialPathWhenReady(activatedWindow);
    }
  });
});

app.on("window-all-closed", () => {
  if (process.platform !== "darwin") {
    app.quit();
  }
});

app.on("before-quit", () => {
  closeAllOpenFiles().catch(() => {});
});
