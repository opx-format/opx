import { Reader, ZipReader, Uint8ArrayWriter, type FileEntry } from "@zip.js/zip.js";
import type { OpxDataset } from "./opxTypes";

const roles = ["a07b1867-53b1-5e8a-99f5-d286f5ab4951", "876c0e37-e09d-565e-8232-8be2c1b1a471",
  "acda08b6-42fc-5d0e-8942-c2ebb8b5f995"];
const profile = "docsys.cloudview.project/1";
const slotSize = 4194304;
const start = 296 + 2 * slotSize;
const decoder = new TextDecoder("utf-8", {fatal:true});

export function isDocSys(dataset: OpxDataset) {
  return dataset.rootDirectory.descriptors.some(d => roles.includes(d.uuid));
}

export function check(ok: unknown, reason: string): asserts ok {
  if (!ok) throw new Error("DocSys project: " + reason);
}

class AssetReader extends Reader<OpxDataset> {
  constructor(private dataset: OpxDataset, private signal: AbortSignal) {
    super(dataset);
    this.size = dataset.fileSize - start;
  }
  async readUint8Array(index: number, length: number) {
    this.signal.throwIfAborted();
    check(Number.isSafeInteger(index) && index >= 0 && index <= this.size && length <= 64 * 2**20, "invalid ZIP range");
    const bytes=await this.dataset.readRange(start + index, Math.min(length, this.size - index));
    this.signal.throwIfAborted();
    return new Uint8Array(bytes);
  }
}

async function readSlot(dataset: OpxDataset, offset: number) {
  const head = await dataset.readRange(offset,56);
  if (new TextDecoder().decode(head.slice(0,8)) !== "DSSTATE1") return;
  const generation = new DataView(head).getBigUint64(8,true);
  const size = Number(new DataView(head).getBigUint64(16,true));
  if (!size || size > slotSize-56) return;
  const body = await dataset.readRange(offset+56,size);
  const input = new Uint8Array(16+size);
  input.set(new Uint8Array(head,8,16));
  input.set(new Uint8Array(body),16);
  const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", input));
  if (!digest.every((byte,i)=>byte===new Uint8Array(head)[24+i])) return;
  try {
    const data = JSON.parse(decoder.decode(body));
    if (data?.profile === profile && data.state && typeof data.state === "object" && !Array.isArray(data.state))
      return {generation, state:data.state};
  } catch { /* A torn slot may leave the other generation readable. */ }
}

export async function openDocSys(dataset: OpxDataset, signal: AbortSignal) {
  const blocks = dataset.rootDirectory.descriptors;
  const h = dataset.superblock;
  check(h.rootDirectoryOffset===136 && !h.featureFlags && !h.spatialIndexOffset && !h.metadataOffset &&
    blocks.length===3 && blocks.every((d,i)=>d.blockType===255 && !d.flags && d.uuid===roles[i] &&
    d.versionMajor===1 && d.versionMinor===0 && d.payloadOffset===296+i*slotSize &&
    d.payloadSize===(i===2?dataset.fileSize-start:slotSize)), "invalid role layout");
  const a = await readSlot(dataset,296);
  const b = await readSlot(dataset,296+slotSize);
  const active = a && (!b || a.generation>=b.generation) ? a : b;
  check(active, "no intact state");
  const reader = new AssetReader(dataset,signal);
  const zip = new ZipReader(reader,{useWebWorkers:false});
  const entries = new Map<string,FileEntry>();
  const names = new Set<string>();
  for await (const entry of zip.getEntriesGenerator()) {
    const name = entry.filename;
    check(!entry.directory && !entry.encrypted && entry.compressionMethod===0 &&
      entry.compressedSize===entry.uncompressedSize && !names.has(name.toLowerCase()) &&
      names.size<100000 && /^(docsys-project\.json$|(?:sources|cache|revit|surface)\/)/.test(name) &&
      !/[\\:\0]/.test(name) && name.split("/").every(p=>p && p!=="." && p!==".."), "invalid ZIP entry");
    names.add(name.toLowerCase());
    entries.set(name,entry);
  }
  async function bytes(name:string, limit=64*2**20) {
    const entry=entries.get(name);
    check(entry && entry.uncompressedSize<=limit, "missing or oversized "+name);
    const data = await entry.getData(new Uint8ArrayWriter(),{checkSignature:true,signal,useWebWorkers:false});
    signal.throwIfAborted();
    return data;
  }
  async function json(name:string,limit?:number) {
    return JSON.parse(decoder.decode(await bytes(name,limit)));
  }
  async function slice(name:string,offset:number,length:number) {
    const entry=entries.get(name);
    check(entry && Number.isSafeInteger(offset) && offset>=0 && Number.isSafeInteger(length) &&
      length>=0 && length<=entry.uncompressedSize-offset,"invalid member range");
    const header = await reader.readUint8Array(entry.offset,30);
    const view=new DataView(header.buffer,header.byteOffset,header.byteLength);
    check(view.getUint32(0,true)===0x04034b50 && view.getUint16(8,true)===0, "invalid local header");
    const n=view.getUint16(26,true);
    check(decoder.decode(await reader.readUint8Array(entry.offset+30,n))===name,"member name mismatch");
    return reader.readUint8Array(entry.offset+30+n+view.getUint16(28,true)+offset,length);
  }
  const manifest=await json("docsys-project.json",2**20);
  check(manifest.profile===profile && Array.isArray(manifest.sources),"invalid manifest");
  for (const key of ["revitModel","surfaceMesh"]) {
    if (manifest[key] || active.state[key]) check(/^[0-9a-f]{32}$/.test(active.state[key]?.token) &&
      manifest[key]?.token===active.state[key]?.token,"inconsistent "+key);
  }
  return {...active, manifest, bytes, json, slice, entries, close:()=>zip.close()};
}
export type Project = Awaited<ReturnType<typeof openDocSys>>;
