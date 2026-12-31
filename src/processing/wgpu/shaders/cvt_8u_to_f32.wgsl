struct Params {
    count : u32,
    _pad0 : u32,
    scale : f32,
    _pad1 : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src8 : array<u32>;
@group(0) @binding(2) var<storage, read_write> dst : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    if (i >= P.count) { return; }
    let word = src8[i / 4u];
    let byte = (word >> ((i % 4u) * 8u)) & 0xffu;
    dst[i] = f32(byte) * P.scale;
}
