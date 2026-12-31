// Writes one frame into column `col` of the ring window.
struct Params {
    plen : u32,
    cap  : u32,
    col  : u32,
    _p0  : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src : array<f32>;
@group(0) @binding(2) var<storage, read_write> window : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let p = gid.y * groups.x * 256u + gid.x;
    if (p >= P.plen) { return; }
    window[p * P.cap + P.col] = src[p];
}
