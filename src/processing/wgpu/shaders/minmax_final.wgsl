struct Params {
    pairCount : u32,
    _p0 : u32,
    _p1 : u32,
    _p2 : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> pairs : array<f32>;
@group(0) @binding(2) var<storage, read_write> outPair : array<f32>;

var<workgroup> wmin : array<f32, 256>;
var<workgroup> wmax : array<f32, 256>;

@compute @workgroup_size(256)
fn main(@builtin(local_invocation_id) lid : vec3u) {
    var mn = 3.4e38;
    var mx = -3.4e38;
    var i = lid.x;
    while (i < P.pairCount) {
        mn = min(mn, pairs[i * 2u]);
        mx = max(mx, pairs[i * 2u + 1u]);
        i += 256u;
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
    if (lid.x == 0u) {
        outPair[0] = wmin[0];
        outPair[1] = wmax[0];
    }
}
