import shaderSource from "./shaders/lines.wgsl?raw";

export function createLinePipeline(device: GPUDevice, format: GPUTextureFormat): GPURenderPipeline {
  const shaderModule = device.createShaderModule({
    label: "OPX debug line shader",
    code: shaderSource
  });

  return device.createRenderPipeline({
    label: "OPX debug line pipeline",
    layout: "auto",
    vertex: {
      module: shaderModule,
      entryPoint: "vs_main"
    },
    fragment: {
      module: shaderModule,
      entryPoint: "fs_main",
      targets: [{ format }]
    },
    primitive: {
      topology: "line-list"
    }
  });
}
