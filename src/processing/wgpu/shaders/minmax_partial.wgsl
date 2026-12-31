// One (min, max) pair per workgroup; minmax_final.wgsl reduces the pairs.
struct Params {
    count : u32,
    _p0 : u32,
    _p1 : u32,
    _p2 : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src : array<f32>;
@group(0) @binding(2) var<storage, read_write> pairs : array<f32>;

var<workgroup> wmin : array<f32, 256>;
var<workgroup> wmax : array<f32, 256>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u,
        @builtin(local_invocation_id) lid : vec3u,
        @builtin(workgroup_id) wid : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    var mn = 3.4e38;
    var mx = -3.4e38;
    if (i < P.count) {
        mn = src[i];
        mx = mn;
    }
    wmin[lid.x] = mn;
    wmax[lid.x] = mx;
    workgroupBarrier();
    for (var stride = 128u; stride > 0u; stride >>= 1u) {
        if (lid.x < stride) {
            wmin[lid.x] = min(wmin[lid.x], wmin[lid.x + stride]);
            wmax[lid.x] = max(wmax[lid.x], wmax[lid.x + stride]);
        }
        workgroupBarrier();
    }
    let pair = wid.y * groups.x + wid.x;
    if (lid.x == 0u && pair * 256u < P.count) {
        pairs[pair * 2u] = wmin[0];
        pairs[pair * 2u + 1u] = wmax[0];
    }
}
