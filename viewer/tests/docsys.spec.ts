import { expect, test } from "@playwright/test";
import { execFileSync } from "node:child_process";
import { readFileSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

test("DocSys binary mesh, state fallback and invalid replacement", async ({ page }) => {
  const root = mkdtempSync(join(tmpdir(), "opx-docsys-"));
  try {
    execFileSync(process.platform === "win32" ? "python" : "python3",
      ["-B", "../tests/docsys_interop.py", "--fixture", root]);
    const file = join(root, "fixture.opx");
    await page.goto("/");
    const input = page.getByTestId("file-input");
    await input.setInputFiles(file);
    await expect(page.getByTestId("docsys-counts")).toContainText("1 triangles");
    await page.locator(".docsys-canvas").click();
    await expect(page.locator(".docsys-panel")).toContainText("Sample door");
    await page.getByText("Instance", { exact: true }).click();
    await expect(page.getByText("Width · 0.90 m")).toBeVisible();
    const bad = readFileSync(file);
    bad[296 + 24] ^= 1;
    await input.setInputFiles({ name: "broken.opx", mimeType: "application/octet-stream", buffer: bad });
    await expect(page.getByTestId("status")).toContainText("no intact state");
    await expect(page.locator(".docsys-canvas")).toHaveCount(0);
    await input.setInputFiles(file);
    await expect(page.locator(".docsys-canvas")).toHaveCount(1);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});
