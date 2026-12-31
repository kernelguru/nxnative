#include <metal_stdlib>
using namespace metal;
struct V { float4 p [[position]]; float2 uv; };
vertex V vs(uint id [[vertex_id]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 2 - 1, 0, 1); return o; }
fragment float4 fs(V i [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s, i.uv) * float4(i.uv, 1, 1); }
