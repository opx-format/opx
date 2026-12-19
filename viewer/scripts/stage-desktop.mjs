import { cpSync, existsSync, mkdirSync, readFileSync, renameSync, rmSync } from "node:fs";
import { spawnSync } from "node:child_process";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const scriptDir = dirname(fileURLToPath(import.meta.url));
const viewerDir = resolve(scriptDir, "..");
const electronDist = resolve(viewerDir, "node_modules", "electron", "dist");
const releaseDir = resolve(viewerDir, "release");
const stageDir = resolve(releaseDir, "win-unpacked");
const appDir = resolve(stageDir, "resources", "app");

if (!existsSync(resolve(viewerDir, "dist", "index.html"))) {
  throw new Error("Viewer build output is missing. Run npm run build before staging the desktop viewer.");
}
if (!stageDir.startsWith(`${releaseDir}\\`)) {
  throw new Error(`Refusing to stage outside the viewer release directory: ${stageDir}`);
}

rmSync(stageDir, { recursive: true, force: true });
mkdirSync(releaseDir, { recursive: true });

if (existsSync(resolve(electronDist, "electron.exe"))) {
  cpSync(electronDist, stageDir, { recursive: true });
} else {
  const electronPackage = JSON.parse(
    readFileSync(resolve(viewerDir, "node_modules", "electron", "package.json"), "utf8")
  );
  const electronGet = await import("@electron/get");
  const archive = await electronGet.downloadArtifact({
    version: electronPackage.version,
    artifactName: "electron",
    platform: "win32",
    arch: "x64"
  });
  mkdirSync(stageDir, { recursive: true });
  const extract = spawnSync("tar.exe", ["-xf", archive, "-C", stageDir], {
    stdio: "inherit",
    windowsHide: true
  });
  if (extract.status !== 0) {
    throw new Error(`Unable to extract Electron runtime archive: ${archive}`);
  }
}

rmSync(resolve(stageDir, "resources", "default_app.asar"), { force: true });
mkdirSync(appDir, { recursive: true });
cpSync(resolve(viewerDir, "dist"), resolve(appDir, "dist"), { recursive: true });
cpSync(resolve(viewerDir, "desktop"), resolve(appDir, "desktop"), { recursive: true });
cpSync(resolve(viewerDir, "package.json"), resolve(appDir, "package.json"));

const stagedExecutable = resolve(stageDir, "opx-viewer.exe");
renameSync(resolve(stageDir, "electron.exe"), stagedExecutable);

console.log(`Staged OPX Viewer desktop app: ${stageDir}`);
console.log(`Executable: ${stagedExecutable}`);
