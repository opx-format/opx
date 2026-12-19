struct CameraUniform {
  view_projection: mat4x4<f32>,
  point_size: f32,
  draw_stride: u32,
  viewport: vec2<f32>,
  clipping_flags: f32,
  _padding_after_clipping_flags_0: f32,
  _padding_after_clipping_flags_1: f32,
  _padding_after_clipping_flags_2: f32,
  clip_min: vec4<f32>,
  clip_max: vec4<f32>,
};

struct VertexOutput {
  @builtin(position) position: vec4<f32>,
  @location(0) color: vec4<f32>,
  @location(1) clipped: f32,
};

@group(0) @binding(0) var<uniform> camera: CameraUniform;
@group(0) @binding(1) var<storage, read> positions: array<f32>;
@group(0) @binding(2) var<storage, read> colors: array<u32>;

fn point_position(index: u32) -> vec3<f32> {
  let base = index * 3u;
  return vec3<f32>(positions[base], positions[base + 1u], positions[base + 2u]);
}

fn unpack_rgba8(color: u32) -> vec4<f32> {
  let r = f32(color & 0xffu) / 255.0;
  let g = f32((color >> 8u) & 0xffu) / 255.0;
  let b = f32((color >> 16u) & 0xffu) / 255.0;
  let a = f32((color >> 24u) & 0xffu) / 255.0;
  return vec4<f32>(r, g, b, a);
}

fn corner_for(index: u32) -> vec2<f32> {
  let local = index % 6u;
  if (local == 0u) { return vec2<f32>(-1.0, -1.0); }
  if (local == 1u) { return vec2<f32>(1.0, -1.0); }
  if (local == 2u) { return vec2<f32>(-1.0, 1.0); }
  if (local == 3u) { return vec2<f32>(-1.0, 1.0); }
  if (local == 4u) { return vec2<f32>(1.0, -1.0); }
  return vec2<f32>(1.0, 1.0);
}

@vertex
fn vs_main(@builtin(vertex_index) vertex_index: u32) -> VertexOutput {
  let point_index = (vertex_index / 6u) * camera.draw_stride;
  let position = point_position(point_index);
  let inside =
    position.x >= camera.clip_min.x &&
    position.x <= camera.clip_max.x &&
    position.y >= camera.clip_min.y &&
    position.y <= camera.clip_max.y &&
    position.z >= camera.clip_min.z &&
    position.z <= camera.clip_max.z;
  var clipped = false;
  if (camera.clipping_flags > 0.5) {
    clipped = inside;
    if (camera.clipping_flags < 1.5) {
      clipped = !inside;
    }
  }
  var clip = camera.view_projection * vec4<f32>(position, 1.0);
  let corner = corner_for(vertex_index);
  let pixel_ndc = vec2<f32>(
    camera.point_size / max(camera.viewport.x, 1.0) * 2.0,
    camera.point_size / max(camera.viewport.y, 1.0) * 2.0
  );
  let expanded_xy = clip.xy + corner * pixel_ndc * clip.w;
  clip = vec4<f32>(expanded_xy.x, expanded_xy.y, clip.z, clip.w);

  var output: VertexOutput;
  output.position = clip;
  output.color = unpack_rgba8(colors[point_index]);
  output.clipped = select(0.0, 1.0, clipped);
  return output;
}

@fragment
fn fs_main(input: VertexOutput) -> @location(0) vec4<f32> {
  if (input.clipped > 0.5) {
    discard;
  }
  return input.color;
}
