// cvt_bgr8_to_ycc.wgsl with one output plane per channel.
struct Params {
    count : u32,
    _pad0 : u32,
    scale : f32,
    _pad1 : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src8 : array<u32>;
@group(0) @binding(2) var<storage, read_write> outY : array<f32>;
@group(0) @binding(3) var<storage, read_write> outCr : array<f32>;
@group(0) @binding(4) var<storage, read_write> outCb : array<f32>;

fn srcByte(i : u32) -> f32 {
    let word = src8[i / 4u];
    return f32((word >> ((i % 4u) * 8u)) & 0xffu) * P.scale;
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let p = gid.y * groups.x * 256u + gid.x;
    if (p >= P.count) { return; }
    let b = srcByte(p * 3u);
    let g = srcByte(p * 3u + 1u);
    let r = srcByte(p * 3u + 2u);
    let y = 0.299 * r + 0.587 * g + 0.114 * b;
    outY[p] = y;
    outCr[p] = (r - y) * 0.713 + 0.5;
    outCb[p] = (b - y) * 0.564 + 0.5;
}
