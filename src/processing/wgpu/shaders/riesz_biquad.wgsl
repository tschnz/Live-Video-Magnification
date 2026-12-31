// RieszTemporalFilter::IIRTemporalFilter() for one cutoff.
struct Params {
    count : u32,
    outPlane : u32,
    b0 : f32,
    b1 : f32,
    b2 : f32,
    a1 : f32,
    a2 : f32,
    _p0 : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> pd : array<f32>;
@group(0) @binding(2) var<storage, read_write> state : array<f32>;
@group(0) @binding(3) var<storage, read_write> outIir : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    if (i >= P.count) { return; }
    let S = P.count;

    for (var comp = 0u; comp < 2u; comp++) {
        let ph = state[comp * S + i] + pd[comp * S + i];
        state[comp * S + i] = ph;
        let r0 = state[(2u + comp) * S + i];
        let r1 = state[(4u + comp) * S + i];
        let res = P.b0 * ph + r0;
        state[(2u + comp) * S + i] = P.b1 * ph + r1 - P.a1 * res;
        state[(4u + comp) * S + i] = P.b2 * ph - P.a2 * res;
        outIir[(P.outPlane + comp) * S + i] = res;
    }
}
