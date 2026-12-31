// Weighted sum over the ring window. Frame j sits in column (head + j) % cap.
struct Params {
    plen : u32,
    cap  : u32,
    w    : u32,
    head : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> window : array<f32>;
@group(0) @binding(2) var<storage, read> weights : array<f32>;
@group(0) @binding(3) var<storage, read_write> outCol : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let p = gid.y * groups.x * 256u + gid.x;
    if (p >= P.plen) { return; }
    var acc = 0.0;
    for (var j = 0u; j < P.w; j++) {
        acc += window[p * P.cap + (P.head + j) % P.cap] * weights[j];
    }
    outCol[p] = acc;
}
