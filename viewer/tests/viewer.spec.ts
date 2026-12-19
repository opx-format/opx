import { expect, test, type Page } from "@playwright/test";
import { existsSync, mkdirSync, statSync } from "node:fs";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const testsDir = dirname(fileURLToPath(import.meta.url));
const repoRoot = resolve(testsDir, "..", "..");
const screenshotDir = resolve(testsDir, "..", "test-output");
const opxFile = process.env.OPX_VIEWER_TEST_FILE ?? resolve(repoRoot, "build", "viewer-test-data", "synthetic.opx");

test.describe("OPX Interactive Viewer foundation", () => {
  test.skip(!existsSync(opxFile), `Viewer OPX fixture is missing: ${opxFile}`);

  test("launches, loads OPX, switches render modes, and captures screenshots", async ({ page }) => {
    mkdirSync(screenshotDir, { recursive: true });
    await page.goto("/?renderer=software");
    await expect(page.getByTestId("viewer-shell")).toBeVisible();
    await expect(page.getByText("OPX Interactive Viewer")).toBeVisible();

    const status = page.getByTestId("status");
    await expect(status).toContainText(/WebGPU ready|Software renderer.*ready|WebGPU is not available|No WebGPU adapter/);
    const initialStatus = (await status.textContent()) ?? "";
    test.skip(initialStatus.includes("WebGPU is not available") || initialStatus.includes("No WebGPU adapter"), initialStatus);

    await page.getByTestId("file-input").setInputFiles(opxFile);
    await expect(status).toContainText("Loaded", { timeout: 20_000 });
    await expect(page.getByTestId("point-render-mode")).toHaveValue("quality");
    await expect(page.getByTestId("point-size")).toHaveValue("3");
    await expect(page.getByTestId("overview-payload-budget")).toHaveValue("128");
    await expect(page.getByTestId("dataset-info")).toContainText("Loaded points");
    await expect(page.getByTestId("dataset-info")).toContainText("Viewing scope");
    await expect(page.getByTestId("layer-panel")).toContainText("PointTile blocks");
    await expect(page.getByTestId("performance-panel")).toContainText("GPU memory");
    await expect(page.getByTestId("performance-panel")).toContainText("Resident tiles");
    await expect(page.getByTestId("performance-panel")).toContainText("Point draw mode");
    await expect(page.getByTestId("performance-panel")).toContainText("Adapter");
    await expect(page.getByTestId("performance-panel")).toContainText("Canvas");
    await expect(page.getByTestId("performance-panel")).toContainText("Presented frames");
    await expect(page.getByTestId("performance-panel")).toContainText("Overview I/O budget");
    await expect(page.getByTestId("performance-panel")).toContainText("Interaction sampling");
    await expect(page.getByTestId("debug-panel")).toContainText("Renderer origin");
    await expect(page.getByTestId("attribute-panel")).toContainText("classification");
    await expect(page.getByTestId("inspector-panel")).toContainText("Click a resident point");

    await captureScreenshot(page, "viewer-loaded-rgb.png");
    await expectCanvasHasVisibleContent(page);

    const canvas = page.getByTestId("viewer-canvas");
    await page.waitForTimeout(700);
    const idleFramesBefore = await presentedFrameCount(page);
    await page.waitForTimeout(700);
    expect(await presentedFrameCount(page)).toBe(idleFramesBefore);

    const box = await canvas.boundingBox();
    expect(box).not.toBeNull();
    const beforeOrbit = await canvas.screenshot();
    const centerX = box!.x + box!.width * 0.55;
    const centerY = box!.y + box!.height * 0.5;
    await page.mouse.move(centerX, centerY);
    await page.mouse.down();
    await page.mouse.move(centerX + 90, centerY + 45, { steps: 6 });
    await page.mouse.up();
    await page.waitForTimeout(100);
    expect(Buffer.compare(beforeOrbit, await canvas.screenshot())).not.toBe(0);
    await expect(page.getByTestId("inspector-panel")).toContainText("Click a resident point");
    expect(await presentedFrameCount(page)).toBeGreaterThan(idleFramesBefore);

    const beforeZoom = await canvas.screenshot();
    await page.mouse.move(centerX, centerY);
    await page.mouse.wheel(0, -240);
    await page.waitForTimeout(100);
    expect(Buffer.compare(beforeZoom, await canvas.screenshot())).not.toBe(0);

    for (const mode of ["intensity", "classification", "height", "rgb"]) {
      await page.getByTestId("render-mode").selectOption(mode);
      await captureScreenshot(page, `viewer-mode-${mode}.png`);
    }

    await page.getByTestId("point-size").fill("6");
    await page.getByTestId("point-render-mode").selectOption("quality");
    await page.getByTestId("streaming-preset").selectOption("detail");
    await expect(status).toContainText("Loaded", { timeout: 20_000 });
    await page.getByTestId("lod-mode").selectOption("coarse");
    await page.getByTestId("cache-budget").fill("500000");
    await page.getByTestId("resident-tile-budget").fill("64");
    await expect(status).toContainText("Loaded", { timeout: 20_000 });
    await page.getByTestId("show-bounding-boxes").check();
    await page.getByTestId("clipping-toggle").check();
    await expect(page.getByTestId("clipping-panel")).toContainText("X min");
    await page.getByTestId("measurement-toggle").check();
    await page.getByTestId("nav-fit").click();
    await page.getByTestId("export-png").click();
    await captureScreenshot(page, "viewer-bounding-boxes.png");

    const dragTransfer = await page.evaluateHandle(() => new DataTransfer());
    await page.dispatchEvent("[data-testid='viewer-viewport']", "dragenter", { dataTransfer: dragTransfer });
    await expect(page.getByTestId("viewer-viewport")).toHaveClass(/drag-active/);
  });
});

async function captureScreenshot(page: Page, name: string): Promise<void> {
  const outputPath = resolve(screenshotDir, name);
  await page.screenshot({ path: outputPath });
  expect(statSync(outputPath).size).toBeGreaterThan(15_000);
  if (process.env.OPX_VIEWER_COMPARE_SCREENSHOTS === "1") {
    await expect(page).toHaveScreenshot(name, { maxDiffPixelRatio: 0.35, threshold: 0.35 });
  }
}

async function presentedFrameCount(page: Page): Promise<number> {
  const value = await page
    .getByTestId("performance-panel")
    .locator("dt", { hasText: "Presented frames" })
    .locator("xpath=following-sibling::dd[1]")
    .textContent();
  return Number((value ?? "0").replaceAll(/[^0-9]/g, ""));
}

async function expectCanvasHasVisibleContent(page: Page): Promise<void> {
  const stats = await page.getByTestId("viewer-canvas").evaluate((element) => {
    const canvas = element as HTMLCanvasElement;
    const context = canvas.getContext("2d");
    if (!context || canvas.width <= 0 || canvas.height <= 0) {
      return { samples: 0, distinctColors: 0 };
    }
    const sampleWidth = Math.min(canvas.width, 96);
    const sampleHeight = Math.min(canvas.height, 96);
    const data = context.getImageData(
      Math.floor((canvas.width - sampleWidth) / 2),
      Math.floor((canvas.height - sampleHeight) / 2),
      sampleWidth,
      sampleHeight
    ).data;
    const colors = new Set<string>();
    for (let i = 0; i < data.length; i += 16) {
      colors.add(`${data[i]},${data[i + 1]},${data[i + 2]},${data[i + 3]}`);
    }
    return { samples: data.length / 4, distinctColors: colors.size };
  });
  expect(stats.samples).toBeGreaterThan(0);
  expect(stats.distinctColors).toBeGreaterThan(1);
}
