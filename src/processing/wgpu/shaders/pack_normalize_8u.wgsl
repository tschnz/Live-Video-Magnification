// Stretches the frame's min/max to 0..255. One invocation per output word.
struct Params {
    count : u32,
    _p0 : u32,
    _p1 : u32,
    _p2 : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src : array<f32>;
@group(0) @binding(2) var<storage, read> mm : array<f32>;
@group(0) @binding(3) var<storage, read_write> dst8 : array<u32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let wordIdx = gid.y * groups.x * 256u + gid.x;
    if (wordIdx * 4u >= P.count) { return; }
    let range = mm[1] - mm[0];
    var scale = 1.0;
    var offset = 0.0;
    if (range > 1e-6) {
        scale = 255.0 / range;
        offset = -mm[0] * 255.0 / range;
    }
    var word : u32 = 0u;
    for (var k : u32 = 0u; k < 4u; k++) {
        let i = wordIdx * 4u + k;
        if (i < P.count) {
            let v = clamp(round(src[i] * scale + offset), 0.0, 255.0);
            word |= u32(v) << (k * 8u);
        }
    }
    dst8[wordIdx] = word;
}
