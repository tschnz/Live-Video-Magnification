// Scales the filtered window to [0,1], amplifies it and keeps the newest column.
struct Params {
    plen : u32,
    w    : u32,
    amp  : f32,
    _p0  : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> filtered : array<f32>;
@group(0) @binding(2) var<storage, read> mm : array<f32>;
@group(0) @binding(3) var<storage, read_write> outCol : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let p = gid.y * groups.x * 256u + gid.x;
    if (p >= P.plen) { return; }
    let range = mm[1] - mm[0];
    var scale = 1.0;
    var shift = 0.0;
    if (range > 1e-12) {
        scale = 1.0 / range;
        shift = -mm[0] / range;
    }
    let v = filtered[p * P.w + (P.w - 1u)] * scale + shift;
    outCol[p] = v * P.amp;
}
