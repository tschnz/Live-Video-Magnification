// iirFilter() plus the level gain.
struct Params {
    count  : u32,
    _pad0  : u32,
    coLow  : f32,
    coHigh : f32,
    gain   : f32,
    _pad1  : f32,
    _pad2  : f32,
    _pad3  : f32,
};
@group(0) @binding(0) var<uniform> P : Params;
@group(0) @binding(1) var<storage, read> src : array<f32>;
@group(0) @binding(2) var<storage, read_write> hi : array<f32>;
@group(0) @binding(3) var<storage, read_write> lo : array<f32>;
@group(0) @binding(4) var<storage, read_write> motion : array<f32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3u,
        @builtin(num_workgroups) groups : vec3u) {
    let i = gid.y * groups.x * 256u + gid.x;
    if (i >= P.count) { return; }
    let s = src[i];
    let h = (1.0 - P.coHigh) * hi[i] + P.coHigh * s;
    let l = (1.0 - P.coLow) * lo[i] + P.coLow * s;
    hi[i] = h;
    lo[i] = l;
    motion[i] = (h - l) * P.gain;
}
