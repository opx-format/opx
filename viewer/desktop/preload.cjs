const { contextBridge, ipcRenderer } = require("electron");

contextBridge.exposeInMainWorld("opxDesktop", {
  onOpenFile(callback) {
    const listener = (_event, descriptor) => callback(descriptor);
    ipcRenderer.on("opx-desktop-open-file", listener);
    return () => ipcRenderer.removeListener("opx-desktop-open-file", listener);
  },
  async readRange(fileId, offset, size) {
    const bytes = await ipcRenderer.invoke("opx-desktop-read-range", fileId, offset, size);
    return bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
  },
  closeFile(fileId) {
    return ipcRenderer.invoke("opx-desktop-close-file", fileId);
  }
});
