import shaderSource from "./shaders/pointcloud.wgsl?raw";

export function createPointCloudPipeline(device: GPUDevice, format: GPUTextureFormat): GPURenderPipeline {
  const shaderModule = device.createShaderModule({
    label: "OPX point cloud shader",
    code: shaderSource
  });

  return device.createRenderPipeline({
    label: "OPX point cloud pipeline",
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
      topology: "triangle-list",
      cullMode: "none"
    }
  });
}
