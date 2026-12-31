// band = cur - cv::pyrUp(down).
struct Params {
    srcW : u32,
    srcH : u32,
    dstW : u32,
    dstH : u32,
    ch   : u32,
    _p0  : u32,
    _p1  : u32,
    _p2  : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> down : array<f32>;
@group(0) @binding(2) var<storage, read> cur : array<f32>;
@group(0) @binding(3) var<storage, read_write> band : array<f32>;

// cv::pyrUp's border is asymmetric: REFLECT_101 below 0, but the last sample repeats at n.
fn pyrupIdx(i : i32, n : i32) -> i32 {
    if (i < 0) { return min(-i, n - 1); }
    if (i >= n) { return n - 1; }
    return i;
}

struct Taps {
    idx : array<u32, 3>,
    w   : array<f32, 3>,
    n   : u32,
};
fn pyrupTaps(x : i32, n : i32) -> Taps {
    var t : Taps;
    if ((x & 1) == 0) {
        let s = x / 2;
        t.idx[0] = u32(pyrupIdx(s - 1, n));
        t.idx[1] = u32(pyrupIdx(s, n));
        t.idx[2] = u32(pyrupIdx(s + 1, n));
        t.w[0] = 0.125; t.w[1] = 0.75; t.w[2] = 0.125;
        t.n = 3u;
    } else {
        let s = (x - 1) / 2;
        t.idx[0] = u32(pyrupIdx(s, n));
        t.idx[1] = u32(pyrupIdx(s + 1, n));
        t.w[0] = 0.5; t.w[1] = 0.5;
        t.n = 2u;
    }
    return t;
}

@compute @workgroup_size(16, 16)
fn main(@builtin(global_invocation_id) gid : vec3u) {
    if (gid.x >= P.dstW || gid.y >= P.dstH) { return; }
    let tx = pyrupTaps(i32(gid.x), i32(P.srcW));
    let ty = pyrupTaps(i32(gid.y), i32(P.srcH));
    for (var c : u32 = 0u; c < P.ch; c++) {
        var up = 0.0;
        for (var j : u32 = 0u; j < ty.n; j++) {
            var rowAcc = 0.0;
            for (var i : u32 = 0u; i < tx.n; i++) {
                rowAcc += tx.w[i] * down[(ty.idx[j] * P.srcW + tx.idx[i]) * P.ch + c];
            }
            up += ty.w[j] * rowAcc;
        }
        let o = (gid.y * P.dstW + gid.x) * P.ch + c;
        band[o] = cur[o] - up;
    }
}
