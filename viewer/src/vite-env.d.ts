/// <reference types="vite/client" />

interface OpxDesktopFileDescriptor {
  id: string;
  name: string;
  path: string;
  size: number;
}

interface OpxDesktopBridge {
  onOpenFile(callback: (file: OpxDesktopFileDescriptor) => void): () => void;
  readRange(fileId: string, offset: number, size: number): Promise<ArrayBuffer>;
  closeFile(fileId: string): Promise<void>;
}

interface Window {
  opxDesktop?: OpxDesktopBridge;
}

declare module "*.wgsl?raw" {
  const source: string;
  export default source;
}
