// filtered = window * G. The window is a ring: frame j sits in column (head + j) % cap.
struct Params {
    plen : u32,
    cap  : u32,
    w    : u32,
    head : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> window : array<f32>;
@group(0) @binding(2) var<storage, read> G : array<f32>;
@group(0) @binding(3) var<storage, read_write> filtered : array<f32>;

@compute @workgroup_size(16, 16)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let g = gid.x;
    let p = gid.z * groups.y * 16u + gid.y;
    if (g >= P.w || p >= P.plen) { return; }
    var acc = 0.0;
    for (var j = 0u; j < P.w; j++) {
        acc += window[p * P.cap + (P.head + j) % P.cap] * G[j * P.w + g];
    }
    filtered[p * P.w + g] = acc;
}
