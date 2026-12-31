// (highpass IIR - lowpass IIR) * amplitude, blurred next by gauss13.
struct Params {
    count : u32,
    _p0 : u32,
    _p1 : u32,
    _p2 : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> iir : array<f32>;
@group(0) @binding(2) var<storage, read> pd : array<f32>;
@group(0) @binding(3) var<storage, read_write> tmp : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    if (i >= P.count) { return; }
    let S = P.count;
    let amp = pd[2u * S + i];
    tmp[i] = (iir[2u * S + i] - iir[i]) * amp;
    tmp[S + i] = (iir[3u * S + i] - iir[S + i]) * amp;
}
