// cv::resize INTER_LINEAR: half-pixel centres, edge clamp.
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
@group(0) @binding(2) var<storage, read_write> outv : array<f32>;

@compute @workgroup_size(16, 16)
fn main(@builtin(global_invocation_id) gid : vec3u) {
    if (gid.x >= P.dstW || gid.y >= P.dstH) { return; }
    let fx = (f32(gid.x) + 0.5) * f32(P.srcW) / f32(P.dstW) - 0.5;
    let fy = (f32(gid.y) + 0.5) * f32(P.srcH) / f32(P.dstH) - 0.5;
    var x0 = i32(floor(fx));
    var y0 = i32(floor(fy));
    var wx = fx - f32(x0);
    var wy = fy - f32(y0);
    if (x0 < 0) { x0 = 0; wx = 0.0; }
    if (x0 >= i32(P.srcW) - 1) { x0 = i32(P.srcW) - 1; wx = 0.0; }
    if (y0 < 0) { y0 = 0; wy = 0.0; }
    if (y0 >= i32(P.srcH) - 1) { y0 = i32(P.srcH) - 1; wy = 0.0; }
    let x1 = min(x0 + 1, i32(P.srcW) - 1);
    let y1 = min(y0 + 1, i32(P.srcH) - 1);

    for (var c : u32 = 0u; c < P.ch; c++) {
        let v00 = src[(u32(y0) * P.srcW + u32(x0)) * P.ch + c];
        let v01 = src[(u32(y0) * P.srcW + u32(x1)) * P.ch + c];
        let v10 = src[(u32(y1) * P.srcW + u32(x0)) * P.ch + c];
        let v11 = src[(u32(y1) * P.srcW + u32(x1)) * P.ch + c];
        let top = v00 + (v01 - v00) * wx;
        let bot = v10 + (v11 - v10) * wx;
        outv[(gid.y * P.dstW + gid.x) * P.ch + c] = top + (bot - top) * wy;
    }
}
