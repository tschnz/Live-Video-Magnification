// Fills planes 1 and 2 of [lowpass, rieszX, rieszY] from plane 0.
struct Params {
    w : u32,
    h : u32,
    _p0 : u32,
    _p1 : u32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read_write> slab : array<f32>;

fn r101(idx : i32, n : i32) -> i32 {
    var i = idx;
    loop {
        if (i >= 0 && i < n) { break; }
        if (i < 0) { i = -i; }
        if (i >= n) { i = 2 * n - 2 - i; }
    }
    return i;
}

const K = array<f32, 5>(-0.2, -0.48, 0.0, 0.48, 0.2);

@compute @workgroup_size(16, 16)
fn main(@builtin(global_invocation_id) gid : vec3u) {
    let W = i32(P.w);
    let H = i32(P.h);
    let x = i32(gid.x);
    let y = i32(gid.y);
    if (x >= W || y >= H) { return; }
    let S = u32(W * H);

    var rx = 0.0;
    var ry = 0.0;
    for (var t = 0; t < 5; t++) {
        rx += K[t] * slab[u32(y * W + r101(x + t - 2, W))];
        ry += K[t] * slab[u32(r101(y + t - 2, H) * W + x)];
    }
    let o = u32(y * W + x);
    slab[S + o] = rx;
    slab[2u * S + o] = ry;
}
