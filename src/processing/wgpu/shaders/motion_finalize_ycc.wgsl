// original + motion with attenuated chroma, OpenCV's float YCrCb2BGR, packed to 8 bit.
// One invocation per output word; a word straddles pixels.
struct Params {
    count  : u32,
    _pad0  : u32,
    scale  : f32,
    offset : f32,
    atten  : f32,
    _pad1  : f32,
    _pad2  : f32,
    _pad3  : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> work : array<f32>;
@group(0) @binding(2) var<storage, read> motion : array<f32>;
@group(0) @binding(3) var<storage, read_write> dst8 : array<u32>;

fn bgrByte(i : u32) -> u32 {
    let p = i / 3u;
    let y  = work[p * 3u]      + motion[p * 3u];
    let cr = work[p * 3u + 1u] + motion[p * 3u + 1u] * P.atten - 0.5;
    let cb = work[p * 3u + 2u] + motion[p * 3u + 2u] * P.atten - 0.5;
    let c = i % 3u;
    var v : f32;
    if (c == 0u) { v = y + 1.773 * cb; }
    else if (c == 1u) { v = y - 0.714 * cr - 0.344 * cb; }
    else { v = y + 1.403 * cr; }
    return u32(clamp(round(v * P.scale + P.offset), 0.0, 255.0));
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let wordIdx = gid.y * groups.x * 256u + gid.x;
    if (wordIdx * 4u >= P.count) { return; }
    var word : u32 = 0u;
    for (var k : u32 = 0u; k < 4u; k++) {
        let i = wordIdx * 4u + k;
        if (i < P.count) {
            word |= bgrByte(i) << (k * 8u);
        }
    }
    dst8[wordIdx] = word;
}
