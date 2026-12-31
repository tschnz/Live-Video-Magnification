// RieszPyramidLevel::computePhaseDifferenceAndAmplitude().
struct Params {
    count : u32,
    _p0 : u32,
    _p1 : u32,
    _p2 : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> cur : array<f32>;
@group(0) @binding(2) var<storage, read> prior : array<f32>;
@group(0) @binding(3) var<storage, read_write> pd : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    if (i >= P.count) { return; }
    let S = P.count;

    let lp = cur[i];
    let rx = cur[S + i];
    let ry = cur[2u * S + i];
    let plp = prior[i];
    let prx = prior[S + i];
    let pry = prior[2u * S + i];

    let qr = lp * plp + rx * prx + ry * pry;
    let qx = prx * (-lp) + rx * plp;
    let qy = pry * (-lp) + ry * plp;

    let xy2 = qx * qx + qy * qy;
    let amp = sqrt(qr * qr + xy2);

    let xyS = sqrt(xy2);
    // xyS scales with the motion, so an epsilon here would suppress small motion. acos would too:
    // in f32 it cannot resolve angles below 3.5e-4 rad.
    var phasePerXy = 0.0;
    if (xyS > 0.0) { phasePerXy = atan2(xyS, qr) / xyS; }
    pd[i] = qx * phasePerXy;
    pd[S + i] = qy * phasePerXy;
    pd[2u * S + i] = sqrt(amp);
}
