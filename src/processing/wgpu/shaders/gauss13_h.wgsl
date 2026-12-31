// Weights come from cv::getGaussianKernel(13, 3.0). gid.z picks the plane.
struct Params {
    w : u32,
    h : u32,
    planes : u32,
    srcPlane : u32,
    dstPlane : u32,
    _p0 : u32,
    _p1 : u32,
    _p2 : u32,
    w0 : vec4f,
    w1 : vec4f,
    w2 : vec4f,
    w3 : vec4f,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src : array<f32>;
@group(0) @binding(2) var<storage, read_write> dst : array<f32>;

fn weight(t : u32) -> f32 {
    let v = array<vec4f, 4>(P.w0, P.w1, P.w2, P.w3)[t / 4u];
    return v[t % 4u];
}

fn r101(idx : i32, n : i32) -> i32 {
    var i = idx;
    loop {
        if (i >= 0 && i < n) { break; }
        if (i < 0) { i = -i; }
        if (i >= n) { i = 2 * n - 2 - i; }
    }
    return i;
}

@compute @workgroup_size(16, 16)
fn main(@builtin(global_invocation_id) gid : vec3u) {
    let W = i32(P.w);
    let H = i32(P.h);
    let x = i32(gid.x);
    let y = i32(gid.y);
    if (x >= W || y >= H || gid.z >= P.planes) { return; }
    let S = u32(W * H);
    let srcBase = (P.srcPlane + gid.z) * S;
    var acc = 0.0;
    for (var t = 0; t < 13; t++) {
        acc += weight(u32(t)) * src[srcBase + u32(y * W + r101(x + t - 6, W))];
    }
    dst[(P.dstPlane + gid.z) * S + u32(y * W + x)] = acc;
}
