// cv::pyrDown.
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
@group(0) @binding(1) var<storage, read> src : array<f32>;
@group(0) @binding(2) var<storage, read_write> dst : array<f32>;

fn reflect101(i : i32, n : i32) -> i32 {
    if (n == 1) { return 0; }
    var v = i;
    if (v < 0) { v = -v; }
    if (v >= n) { v = 2 * n - 2 - v; }
    return v;
}

@compute @workgroup_size(16, 16)
fn main(@builtin(global_invocation_id) gid : vec3u) {
    if (gid.x >= P.dstW || gid.y >= P.dstH) { return; }
    var w5 = array<f32, 5>(0.0625, 0.25, 0.375, 0.25, 0.0625);
    let sw = i32(P.srcW);
    let sh = i32(P.srcH);
    for (var c : u32 = 0u; c < P.ch; c++) {
        var acc = 0.0;
        for (var j = -2; j <= 2; j++) {
            let sy = u32(reflect101(i32(gid.y) * 2 + j, sh));
            var rowAcc = 0.0;
            for (var i = -2; i <= 2; i++) {
                let sx = u32(reflect101(i32(gid.x) * 2 + i, sw));
                rowAcc += w5[i + 2] * src[(sy * P.srcW + sx) * P.ch + c];
            }
            acc += w5[j + 2] * rowAcc;
        }
        dst[(gid.y * P.dstW + gid.x) * P.ch + c] = acc;
    }
}
