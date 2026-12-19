import { expect, test } from "@playwright/test";

test("initializes the WebGPU point-cloud pipeline without shader errors", async ({ page }) => {
  const rendererErrors: string[] = [];
  page.on("console", (message) => {
    const text = message.text();
    if (/WGSL|ShaderModule|RenderPipeline|WebGPU uncaptured error/i.test(text)) {
      rendererErrors.push(text);
    }
  });

  await page.goto("/");
  const status = page.getByTestId("status");
  await expect(status).toContainText("ready");

  const statusText = (await status.textContent()) ?? "";
  test.skip(!statusText.includes("WebGPU ready"), `WebGPU is unavailable in this browser: ${statusText}`);

  await page.waitForTimeout(500);
  expect(rendererErrors).toEqual([]);

  const canvasSize = await page.getByTestId("viewer-canvas").evaluate((element) => {
    const canvas = element as HTMLCanvasElement;
    return { width: canvas.width, height: canvas.height };
  });
  expect(canvasSize.width).toBeGreaterThan(0);
  expect(canvasSize.height).toBeGreaterThan(0);
});
