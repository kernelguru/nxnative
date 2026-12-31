#include <metal_stdlib>
using namespace metal;
struct V { float4 p [[position]]; float2 uv; };
vertex V vs0(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 2.0 - c[0].x, sin(c[1].y * 0.0), 1); return o; }
fragment float4 fs0(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 1.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 0.0, 1); return a; }
vertex V vs1(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 3.0 - c[1].x, sin(c[1].y * 1.0), 1); return o; }
fragment float4 fs1(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 2.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 1.0, 1); return a; }
vertex V vs2(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 4.0 - c[2].x, sin(c[1].y * 2.0), 1); return o; }
fragment float4 fs2(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 3.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 2.0, 1); return a; }
vertex V vs3(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 5.0 - c[3].x, sin(c[1].y * 3.0), 1); return o; }
fragment float4 fs3(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 4.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 3.0, 1); return a; }
vertex V vs4(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 6.0 - c[0].x, sin(c[1].y * 4.0), 1); return o; }
fragment float4 fs4(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 5.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 4.0, 1); return a; }
vertex V vs5(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 7.0 - c[1].x, sin(c[1].y * 5.0), 1); return o; }
fragment float4 fs5(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 6.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 5.0, 1); return a; }
vertex V vs6(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 8.0 - c[2].x, sin(c[1].y * 6.0), 1); return o; }
fragment float4 fs6(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 7.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 6.0, 1); return a; }
vertex V vs7(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 9.0 - c[3].x, sin(c[1].y * 7.0), 1); return o; }
fragment float4 fs7(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 8.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 7.0, 1); return a; }
vertex V vs8(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 10.0 - c[0].x, sin(c[1].y * 8.0), 1); return o; }
fragment float4 fs8(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 9.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 8.0, 1); return a; }
vertex V vs9(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 11.0 - c[1].x, sin(c[1].y * 9.0), 1); return o; }
fragment float4 fs9(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 10.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 9.0, 1); return a; }
vertex V vs10(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 12.0 - c[2].x, sin(c[1].y * 10.0), 1); return o; }
fragment float4 fs10(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 11.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 10.0, 1); return a; }
vertex V vs11(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 13.0 - c[3].x, sin(c[1].y * 11.0), 1); return o; }
fragment float4 fs11(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 12.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 11.0, 1); return a; }
vertex V vs12(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 14.0 - c[0].x, sin(c[1].y * 12.0), 1); return o; }
fragment float4 fs12(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 13.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 12.0, 1); return a; }
vertex V vs13(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 15.0 - c[1].x, sin(c[1].y * 13.0), 1); return o; }
fragment float4 fs13(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 14.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 13.0, 1); return a; }
vertex V vs14(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 16.0 - c[2].x, sin(c[1].y * 14.0), 1); return o; }
fragment float4 fs14(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 15.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 14.0, 1); return a; }
vertex V vs15(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 17.0 - c[3].x, sin(c[1].y * 15.0), 1); return o; }
fragment float4 fs15(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 16.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 15.0, 1); return a; }
vertex V vs16(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 18.0 - c[0].x, sin(c[1].y * 16.0), 1); return o; }
fragment float4 fs16(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 17.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 16.0, 1); return a; }
vertex V vs17(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 19.0 - c[1].x, sin(c[1].y * 17.0), 1); return o; }
fragment float4 fs17(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 18.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 17.0, 1); return a; }
vertex V vs18(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 20.0 - c[2].x, sin(c[1].y * 18.0), 1); return o; }
fragment float4 fs18(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 19.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 18.0, 1); return a; }
vertex V vs19(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 21.0 - c[3].x, sin(c[1].y * 19.0), 1); return o; }
fragment float4 fs19(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 20.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 19.0, 1); return a; }
vertex V vs20(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 22.0 - c[0].x, sin(c[1].y * 20.0), 1); return o; }
fragment float4 fs20(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 21.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 20.0, 1); return a; }
vertex V vs21(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 23.0 - c[1].x, sin(c[1].y * 21.0), 1); return o; }
fragment float4 fs21(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 22.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 21.0, 1); return a; }
vertex V vs22(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 24.0 - c[2].x, sin(c[1].y * 22.0), 1); return o; }
fragment float4 fs22(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 23.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 22.0, 1); return a; }
vertex V vs23(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 25.0 - c[3].x, sin(c[1].y * 23.0), 1); return o; }
fragment float4 fs23(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 24.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 23.0, 1); return a; }
vertex V vs24(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 26.0 - c[0].x, sin(c[1].y * 24.0), 1); return o; }
fragment float4 fs24(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 25.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 24.0, 1); return a; }
vertex V vs25(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 27.0 - c[1].x, sin(c[1].y * 25.0), 1); return o; }
fragment float4 fs25(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 26.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 25.0, 1); return a; }
vertex V vs26(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 28.0 - c[2].x, sin(c[1].y * 26.0), 1); return o; }
fragment float4 fs26(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 27.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 26.0, 1); return a; }
vertex V vs27(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 29.0 - c[3].x, sin(c[1].y * 27.0), 1); return o; }
fragment float4 fs27(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 28.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 27.0, 1); return a; }
vertex V vs28(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 30.0 - c[0].x, sin(c[1].y * 28.0), 1); return o; }
fragment float4 fs28(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 29.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 28.0, 1); return a; }
vertex V vs29(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 31.0 - c[1].x, sin(c[1].y * 29.0), 1); return o; }
fragment float4 fs29(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 30.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 29.0, 1); return a; }
vertex V vs30(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 32.0 - c[2].x, sin(c[1].y * 30.0), 1); return o; }
fragment float4 fs30(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 31.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 30.0, 1); return a; }
vertex V vs31(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 33.0 - c[3].x, sin(c[1].y * 31.0), 1); return o; }
fragment float4 fs31(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 32.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 31.0, 1); return a; }
vertex V vs32(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 34.0 - c[0].x, sin(c[1].y * 32.0), 1); return o; }
fragment float4 fs32(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 33.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 32.0, 1); return a; }
vertex V vs33(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 35.0 - c[1].x, sin(c[1].y * 33.0), 1); return o; }
fragment float4 fs33(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 34.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 33.0, 1); return a; }
vertex V vs34(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 36.0 - c[2].x, sin(c[1].y * 34.0), 1); return o; }
fragment float4 fs34(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 35.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 34.0, 1); return a; }
vertex V vs35(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 37.0 - c[3].x, sin(c[1].y * 35.0), 1); return o; }
fragment float4 fs35(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 36.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 35.0, 1); return a; }
vertex V vs36(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 38.0 - c[0].x, sin(c[1].y * 36.0), 1); return o; }
fragment float4 fs36(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 37.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 36.0, 1); return a; }
vertex V vs37(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 39.0 - c[1].x, sin(c[1].y * 37.0), 1); return o; }
fragment float4 fs37(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 38.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 37.0, 1); return a; }
vertex V vs38(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 40.0 - c[2].x, sin(c[1].y * 38.0), 1); return o; }
fragment float4 fs38(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 39.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 38.0, 1); return a; }
vertex V vs39(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 41.0 - c[3].x, sin(c[1].y * 39.0), 1); return o; }
fragment float4 fs39(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 40.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 39.0, 1); return a; }
vertex V vs40(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 42.0 - c[0].x, sin(c[1].y * 40.0), 1); return o; }
fragment float4 fs40(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 41.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 40.0, 1); return a; }
vertex V vs41(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 43.0 - c[1].x, sin(c[1].y * 41.0), 1); return o; }
fragment float4 fs41(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 42.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 41.0, 1); return a; }
vertex V vs42(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 44.0 - c[2].x, sin(c[1].y * 42.0), 1); return o; }
fragment float4 fs42(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 43.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 42.0, 1); return a; }
vertex V vs43(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 45.0 - c[3].x, sin(c[1].y * 43.0), 1); return o; }
fragment float4 fs43(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 44.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 43.0, 1); return a; }
vertex V vs44(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 46.0 - c[0].x, sin(c[1].y * 44.0), 1); return o; }
fragment float4 fs44(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 45.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 44.0, 1); return a; }
vertex V vs45(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 47.0 - c[1].x, sin(c[1].y * 45.0), 1); return o; }
fragment float4 fs45(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 46.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 45.0, 1); return a; }
vertex V vs46(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 48.0 - c[2].x, sin(c[1].y * 46.0), 1); return o; }
fragment float4 fs46(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 47.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 46.0, 1); return a; }
vertex V vs47(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 49.0 - c[3].x, sin(c[1].y * 47.0), 1); return o; }
fragment float4 fs47(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 48.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 47.0, 1); return a; }
vertex V vs48(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 50.0 - c[0].x, sin(c[1].y * 48.0), 1); return o; }
fragment float4 fs48(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 49.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 48.0, 1); return a; }
vertex V vs49(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 51.0 - c[1].x, sin(c[1].y * 49.0), 1); return o; }
fragment float4 fs49(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 50.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 49.0, 1); return a; }
vertex V vs50(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 52.0 - c[2].x, sin(c[1].y * 50.0), 1); return o; }
fragment float4 fs50(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 51.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 50.0, 1); return a; }
vertex V vs51(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 53.0 - c[3].x, sin(c[1].y * 51.0), 1); return o; }
fragment float4 fs51(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 52.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 51.0, 1); return a; }
vertex V vs52(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 54.0 - c[0].x, sin(c[1].y * 52.0), 1); return o; }
fragment float4 fs52(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 53.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 52.0, 1); return a; }
vertex V vs53(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 55.0 - c[1].x, sin(c[1].y * 53.0), 1); return o; }
fragment float4 fs53(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 54.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 53.0, 1); return a; }
vertex V vs54(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 56.0 - c[2].x, sin(c[1].y * 54.0), 1); return o; }
fragment float4 fs54(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 55.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 54.0, 1); return a; }
vertex V vs55(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 57.0 - c[3].x, sin(c[1].y * 55.0), 1); return o; }
fragment float4 fs55(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 56.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 55.0, 1); return a; }
vertex V vs56(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 58.0 - c[0].x, sin(c[1].y * 56.0), 1); return o; }
fragment float4 fs56(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 57.0); for (int k = 0; k < 1; k++) a = a * a + float4(v.uv, 56.0, 1); return a; }
vertex V vs57(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 59.0 - c[1].x, sin(c[1].y * 57.0), 1); return o; }
fragment float4 fs57(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 58.0); for (int k = 0; k < 2; k++) a = a * a + float4(v.uv, 57.0, 1); return a; }
vertex V vs58(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 60.0 - c[2].x, sin(c[1].y * 58.0), 1); return o; }
fragment float4 fs58(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 59.0); for (int k = 0; k < 3; k++) a = a * a + float4(v.uv, 58.0, 1); return a; }
vertex V vs59(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 61.0 - c[3].x, sin(c[1].y * 59.0), 1); return o; }
fragment float4 fs59(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 60.0); for (int k = 0; k < 4; k++) a = a * a + float4(v.uv, 59.0, 1); return a; }
vertex V vs60(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 62.0 - c[0].x, sin(c[1].y * 60.0), 1); return o; }
fragment float4 fs60(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 61.0); for (int k = 0; k < 5; k++) a = a * a + float4(v.uv, 60.0, 1); return a; }
vertex V vs61(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 63.0 - c[1].x, sin(c[1].y * 61.0), 1); return o; }
fragment float4 fs61(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 62.0); for (int k = 0; k < 6; k++) a = a * a + float4(v.uv, 61.0, 1); return a; }
vertex V vs62(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 64.0 - c[2].x, sin(c[1].y * 62.0), 1); return o; }
fragment float4 fs62(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 63.0); for (int k = 0; k < 7; k++) a = a * a + float4(v.uv, 62.0, 1); return a; }
vertex V vs63(uint id [[vertex_id]], constant float4 *c [[buffer(0)]]) { V o; o.uv = float2((id << 1) & 2, id & 2); o.p = float4(o.uv * 65.0 - c[3].x, sin(c[1].y * 63.0), 1); return o; }
fragment float4 fs63(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { float4 a = t.sample(s, v.uv * 64.0); for (int k = 0; k < 8; k++) a = a * a + float4(v.uv, 63.0, 1); return a; }
