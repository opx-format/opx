import shaderSource from "./shaders/pointcloud-fast.wgsl?raw";

export function createFastPointCloudPipeline(device: GPUDevice, format: GPUTextureFormat): GPURenderPipeline {
  const shaderModule = device.createShaderModule({
    label: "OPX fast point cloud shader",
    code: shaderSource
  });

  return device.createRenderPipeline({
    label: "OPX fast point cloud pipeline",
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
      topology: "point-list"
    }
  });
}
