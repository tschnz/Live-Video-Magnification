// RieszPyramidLevel::amplify() after the blur.
struct Params {
    count : u32,
    _p0 : u32,
    alpha : f32,
    threshold : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> chg : array<f32>;
@group(0) @binding(2) var<storage, read> pd : array<f32>;
@group(0) @binding(3) var<storage, read> old : array<f32>;
@group(0) @binding(4) var<storage, read_write> cur : array<f32>;

const KNEE2 = 1e-6; // kAmplitudeKnee^2 in RieszPyramid.cpp

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    if (i >= P.count) { return; }
    let S = P.count;

    let ab = pd[3u * S + i];
    let inv = ab / (ab * ab + KNEE2);
    let tc = chg[i] * inv;
    let ts = chg[S + i] * inv;

    let magV = sqrt(tc * tc + ts * ts);
    let magV2 = min(magV * P.alpha, P.threshold);

    var sinPerMag = 0.0;
    if (magV > 0.0) { sinPerMag = sin(magV2) / magV; }
    let pairm = old[S + i] * tc + old[2u * S + i] * ts;

    cur[i] = old[i] * cos(magV2) - pairm * sinPerMag;
}
