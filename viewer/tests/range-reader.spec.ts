import { expect, test } from "@playwright/test";

import { OpxBinaryReader } from "../src/core/opxBinaryReader";
import { OpxMemoryRangeReader } from "../src/core/opxRangeReader";

test.describe("OPX browser range reader", () => {
  test("reads exact slices", async () => {
    const bytes = new Uint8Array([1, 2, 3, 4, 5, 6]);
    const reader = new OpxMemoryRangeReader(bytes.buffer);
    const slice = new Uint8Array(await reader.read(2, 3));
    expect(Array.from(slice)).toEqual([3, 4, 5]);
  });

  test("rejects out-of-range reads", async () => {
    const reader = new OpxMemoryRangeReader(new Uint8Array([1, 2]).buffer);
    await expect(reader.read(1, 4)).rejects.toThrow(/exceeds file size/);
  });

  test("exposes checked binary byte ranges without copying", () => {
    const source = new Uint8Array([1, 2, 3, 4]);
    const bytes = new OpxBinaryReader(source.buffer).readBytes(3);
    source[1] = 9;
    expect(Array.from(bytes)).toEqual([1, 9, 3]);
  });
});
