struct CameraUniform {
  view_projection: mat4x4<f32>,
  point_size: f32,
  viewport: vec2<f32>,
  _padding: f32,
};

struct LineVertex {
  position: vec4<f32>,
  color: vec4<f32>,
};

struct VertexOutput {
  @builtin(position) position: vec4<f32>,
  @location(0) color: vec4<f32>,
};

@group(0) @binding(0) var<uniform> camera: CameraUniform;
@group(0) @binding(1) var<storage, read> lines: array<LineVertex>;

@vertex
fn vs_main(@builtin(vertex_index) vertex_index: u32) -> VertexOutput {
  let vertex = lines[vertex_index];
  var output: VertexOutput;
  output.position = camera.view_projection * vec4<f32>(vertex.position.xyz, 1.0);
  output.color = vertex.color;
  return output;
}

@fragment
fn fs_main(input: VertexOutput) -> @location(0) vec4<f32> {
  return input.color;
}
