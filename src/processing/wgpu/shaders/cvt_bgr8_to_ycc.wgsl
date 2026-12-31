// OpenCV's float BGR2YCrCb (delta 0.5).
struct Params {
    count : u32,
    _pad0 : u32,
    scale : f32,
    _pad1 : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src8 : array<u32>;
@group(0) @binding(2) var<storage, read_write> dst : array<f32>;

fn srcByte(i : u32) -> f32 {
    let word = src8[i / 4u];
    return f32((word >> ((i % 4u) * 8u)) & 0xffu) * P.scale;
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    if (i >= P.count) { return; }
    let p = i / 3u;
    let b = srcByte(p * 3u);
    let g = srcByte(p * 3u + 1u);
    let r = srcByte(p * 3u + 2u);
    let y = 0.299 * r + 0.587 * g + 0.114 * b;
    let c = i % 3u;
    var v : f32;
    if (c == 0u) { v = y; }
    else if (c == 1u) { v = (r - y) * 0.713 + 0.5; }
    else { v = (b - y) * 0.564 + 0.5; }
    dst[i] = v;
}
