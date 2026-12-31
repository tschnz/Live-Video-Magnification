// One invocation per output word, so no two write the same u32.
struct Params {
    count  : u32,
    _pad0  : u32,
    scale  : f32,
    offset : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> a : array<f32>;
@group(0) @binding(2) var<storage, read> b : array<f32>;
@group(0) @binding(3) var<storage, read_write> dst8 : array<u32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let wordIdx = gid.y * groups.x * 256u + gid.x;
    if (wordIdx * 4u >= P.count) { return; }
    var word : u32 = 0u;
    for (var k : u32 = 0u; k < 4u; k++) {
        let i = wordIdx * 4u + k;
        if (i < P.count) {
            let v = clamp(round((a[i] + b[i]) * P.scale + P.offset), 0.0, 255.0);
            word |= u32(v) << (k * 8u);
        }
    }
    dst8[wordIdx] = word;
}
