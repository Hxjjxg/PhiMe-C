// PhiSketch "paper" noise (噪域), the same steps as phisketch style.area_field + ink_mask + the GPU composite.
// Units: the virtual frame is 1080 tall (phisketch's H) and _VSize.x wide (1080 * aspect). Work grid = 4 units
// (phisketch: half an 8-unit ink cell). Rows: y grows DOWN everywhere in the maths (image rows), see vy().
// Passes except 14 are full-screen Blits; the C# / native side runs them in this order:
//   0 parity      game block RTs -> work grid, normal XOR subtract                  (R8, work)
//   1 jfaInit     seeds: rg = nearest outside pixel, ba = nearest inside pixel      (ARGBFloat, work)
//   2 jfaStep     one jump-flood step of size _Step                                 (ARGBFloat, work)
//   3 dist        din, dout in work px (capped at 2000, like phisketch)             (RGFloat, work)
//   4 width       r = local width W in units (15x15 ellipse max of din and dout)    (RFloat, work)
//   5 field       warped signed distance vs the torn threshold -> hit 0/1          (R8, work)
//   6 cells       2x2 area mean > 127 -> the 8-unit ink cells                       (R8, cells, bilinear)
//   7 blurH/8 blurV  Gaussian (sigma _Sigma, in texels of the target)               (R8 / RHalf)
//   9 thresh      half mask + grain - 128 > 118                                     (R8, half, bilinear)
//  10 sharpen     half -> native: bilinear, > 127                                    (R8, native)
//  11 erodeH/12 erodeV  min filter of _Rad texels (rim)                              (R8, native)
//  13 composite   ink texture, the game seen through, rim (alpha-blended onto the screen)
//  14 fx          CPU clip-space chips/shards, vertex colour and native-pixel rim antialiasing
//  15 washCov     disabled RT union max(r,g), quarter-size R8 (rows down)
//  16 washColor   blurred coverage -> straight-alpha ink tint, quarter-size ARGB32 (under notes)
//  17 paper       opaque paper crop in virtual units + native-frame paper.vignette(strength=.07)
//  18 over        straight-alpha layer over the camera target
//  19 lanczosH    associated-alpha 2x pen -> native width, a=3; 8-bit intermediate
//  20 lanczosV    2x height -> native height, a=3; un-premultiply
//  21 touch       bilinear, sigma-6-unit coverage in noise mask only, red alpha .45 (no GLOW)
//  22 pen         CPU pen mesh into transparent 2x RT, source-over with associated RGB
//  23 touchUp     explicit bilinear touch coverage -> four-unit grid before the sigma-6 blur
//  24 uiOver      camera UI (premultiplied, already in the active colour space) -> straight over
Shader "Hidden/PhiSketch/Noise"
{
    Properties
    {
        _MainTex ("src", 2D) = "black" {}
    }
    CGINCLUDE
    #include "UnityCG.cginc"
    #pragma target 3.5

    sampler2D _MainTex;     float4 _MainTex_TexelSize;
    sampler2D _Normal, _Subtract;   // the game's block RTs
    float4 _CovMask;        // which channels of the block RTs are coverage (weights, max taken)
    float _CovFlipY;        // 1: the block RTs are upside down relative to our rows
    sampler2D _Aux;         float4 _Aux_TexelSize;
    sampler2D _Aux2;
    sampler2D _VNoise;      // 64 x 128 RFloat: rows 0..63 = N1, 64..127 = N2 (point)
    sampler2D _Grain;       // half-size grain (phisketch grain(k)), 0..1 = 0..255
    float4 _GrainSize;      // its size in texels (1200 x 540 for the 2400-unit frame)
    sampler2D _Ink;         // ink texture, 2400 x 1080 virtual units
    sampler2D _Game;        // the game layer with alpha (lines + notes), seen through the ink
    float4 _VSize;          // virtual width, height (1080), 1/w, 1/h
    float4 _Work;           // work grid w, h, 1/w, 1/h
    float _Step, _Sigma, _Rad, _Tau, _Grow, _Gain;
    float4 _RimOff;         // rim offset in native px (xy)
    float4 _RimColor, _InkFill;
    float4 _Native;         // native w, h, 1/w, 1/h
    float _Linear;         // QualitySettings.activeColorSpace, independent of this bundle's build project
    float3 screenColor(float3 c) {
        float3 lo = c / 12.92;
        float3 hi = pow(max((c + .055) / 1.055, 0), 2.4);
        return _Linear > .5 ? lerp(lo, hi, step(.04045, c)) : c;
    }
    float3 srgbColor(float3 c) {
        float3 lo = c * 12.92;
        float3 hi = 1.055 * pow(max(c, 0), 1.0 / 2.4) - .055;
        return _Linear > .5 ? lerp(lo, hi, step(.0031308, c)) : c;
    }
    // Our pen RT has a fixed texture orientation; the main camera's projection can be unrelated.
    float4 penPosition(float4 vertex) {
        float y = vertex.y;
        #if UNITY_UV_STARTS_AT_TOP
            y = -y;
        #endif
        return float4(vertex.x, y, 0, 1);
    }
    float4 colorAt(float2 p) {
        return tex2Dlod(_MainTex, float4((p + .5) * abs(_MainTex_TexelSize.xy), 0, 0));
    }

    // image row (0 = top) from a Blit uv
    float2 rowsDown(float2 uv) { return float2(uv.x, 1.0 - uv.y); }
    // pixel index of the target from uv (uv at pixel centres)
    float2 pix(float2 uv, float2 size) { return floor(rowsDown(uv) * size); }
    // sample a texture by pixel index (rows down), point textures
    float4 at(sampler2D t, float2 p, float4 texel) { return tex2Dlod(t, float4((p.x + 0.5) * texel.x, 1.0 - (p.y + 0.5) * texel.y, 0, 0)); }

    float cov(sampler2D t, float2 uvDown) {
        float2 uv = float2(uvDown.x, _CovFlipY > 0.5 ? uvDown.y : 1.0 - uvDown.y);
        float4 c = tex2Dlod(t, float4(uv, 0, 0));
        float4 w = c * _CovMask;
        return max(max(w.r, w.g), max(w.b, w.a));
    }

    // phisketch VNoise.arr (n = 64): smoothstep-faded bilinear value noise
    float vtab(int which, float x0, float y0) {
        return tex2Dlod(_VNoise, float4((x0 + 0.5) / 64.0, 1.0 - (y0 + which * 64 + 0.5) / 128.0, 0, 0)).r;
    }
    float vnoise(int which, float x, float y) {
        float xi = floor(x), yi = floor(y);
        float fx = x - xi, fy = y - yi;
        fx = fx * fx * (3 - 2 * fx);
        fy = fy * fy * (3 - 2 * fy);
        float x0 = xi - 64 * floor(xi / 64), y0 = yi - 64 * floor(yi / 64);
        float x1 = x0 + 1 >= 64 ? 0 : x0 + 1, y1 = y0 + 1 >= 64 ? 0 : y0 + 1;
        float a = vtab(which, x0, y0), b = vtab(which, x1, y0), c = vtab(which, x0, y1), d = vtab(which, x1, y1);
        return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
    }

    struct v2f { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
    v2f vert(appdata_img v) { v2f o; o.pos = UnityObjectToClipPos(v.vertex); o.uv = v.texcoord; return o; }
    ENDCG

    SubShader
    {
        Cull Off ZWrite Off ZTest Always

        // 0 parity
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 p = pix(i.uv, _Work.xy);
                float2 c = (p + 0.5) * _Work.zw;   // the work cell centre, as a fraction of the frame (rows down)
                float n = cov(_Normal, c) > 0.5 ? 1 : 0;
                float s = cov(_Subtract, c) > 0.5 ? 1 : 0;
                return abs(n - s);
            }
            ENDCG }

        // 1 jfaInit: rg = nearest pixel with par 0 (for din), ba = nearest pixel with par 1 (for dout); -1 = none
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 p = pix(i.uv, _Work.xy);
                float par = at(_MainTex, p, _MainTex_TexelSize).r;
                return par > 0.5 ? float4(-1, -1, p) : float4(p, -1, -1);
            }
            ENDCG }

        // 2 jfaStep
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 p = pix(i.uv, _Work.xy);
                float4 best = float4(-1, -1, -1, -1);
                float d0 = 1e20, d1 = 1e20;
                for (int y = -1; y <= 1; y++)
                    for (int x = -1; x <= 1; x++) {
                        float2 q = p + float2(x, y) * _Step;
                        if (q.x < 0 || q.y < 0 || q.x >= _Work.x || q.y >= _Work.y) continue;
                        float4 s = at(_MainTex, q, _MainTex_TexelSize);
                        if (s.x >= 0) { float2 e = s.xy - p; float d = dot(e, e); if (d < d0) { d0 = d; best.xy = s.xy; } }
                        if (s.z >= 0) { float2 e = s.zw - p; float d = dot(e, e); if (d < d1) { d1 = d; best.zw = s.zw; } }
                    }
                return best;
            }
            ENDCG }

        // 3 dist: r = din (inside: to the nearest outside pixel), g = dout; 0 on the own side, capped at 2000
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 p = pix(i.uv, _Work.xy);
                float4 s = at(_MainTex, p, _MainTex_TexelSize);
                float par = at(_Aux, p, _Aux_TexelSize).r;
                float din = 0, dout = 0;
                if (par > 0.5) din = s.x >= 0 ? length(s.xy - p) : 2000;
                else dout = s.z >= 0 ? length(s.zw - p) : 2000;
                return float4(min(din, 2000), min(dout, 2000), 0, 0);
            }
            ENDCG }

        // 4 width: W = min(dilate15(din), dilate15(dout)) * f * 2, ellipse 15 x 15 (cv2.MORPH_ELLIPSE)
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 p = pix(i.uv, _Work.xy);
                float mi = 0, mo = 0;
                for (int y = -7; y <= 7; y++) {
                    // cv2 ellipse rows: half width = round(7 * sqrt(1 - (y/7)^2)) (7.5 for the 15 box)
                    float hw = floor(7.0 * sqrt(max(0.0, 1.0 - (y * y) / 56.25)) + 0.5);
                    for (int x = -7; x <= 7; x++) {
                        if (abs(x) > hw) continue;
                        float2 q = clamp(p + float2(x, y), 0, _Work.xy - 1);   // BORDER_REPLICATE
                        float2 d = at(_MainTex, q, _MainTex_TexelSize).rg;
                        mi = max(mi, d.r);
                        mo = max(mo, d.g);
                    }
                }
                return min(mi, mo) * 4 * 2;
            }
            ENDCG }

        // 5 field: sd' = sd(p + warp) (bilinear, replicate), R from the width, torn threshold
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float sdAt(float2 q) {   // signed distance in units at work pixel q (integer), replicate border
                q = clamp(q, 0, _Work.xy - 1);
                float2 d = at(_MainTex, q, _MainTex_TexelSize).rg;
                return (d.g - d.r) * 4;
            }
            float4 frag(v2f i) : SV_Target {
                float2 P = pix(i.uv, _Work.xy);
                float x = P.x * 4 + 2, y = P.y * 4 + 2;
                float t = _Tau;
                float dx = 20 * vnoise(0, x / 95 + t * 0.9, y / 95 + 7) + 7 * vnoise(1, x / 31 - t * 1.7, y / 31 + 3);
                float dy = 20 * vnoise(0, x / 95 + 13, y / 95 - t * 0.8) + 7 * vnoise(1, x / 31 + 5, y / 31 + t * 1.5);
                // cv2.remap INTER_LINEAR at (X + dx/f, Y + dy/f)
                float2 m = P + float2(dx, dy) / 4;
                float2 m0 = floor(m), fr = m - m0;
                float sd = lerp(lerp(sdAt(m0), sdAt(m0 + float2(1, 0)), fr.x),
                                lerp(sdAt(m0 + float2(0, 1)), sdAt(m0 + float2(1, 1)), fr.x), fr.y);
                float W = at(_Aux, P, _Aux_TexelSize).r;
                float R = (5 + clamp(0.22 * W, 2, 40)) * _Grow;
                float nv = 0.68 * vnoise(0, x / 46 + t * 1.9, y / 46 - t * 1.4) + 0.42 * vnoise(1, x / 19 - t * 3.1, y / 19 + t * 2.6);
                return sd < R * nv ? 1 : 0;
            }
            ENDCG }

        // 6 cells: cv2.resize INTER_AREA by 1/2, then > 127 (2 of the 4 work pixels or more)
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 c = pix(i.uv, floor(_Work.xy / 2));
                float s = 0;
                for (int y = 0; y < 2; y++)
                    for (int x = 0; x < 2; x++) s += at(_MainTex, c * 2 + float2(x, y), _MainTex_TexelSize).r;
                return s >= 2 ? 1 : 0;
            }
            ENDCG }

        // 7 blurH, 8 blurV: Gaussian, sigma in texels of the source, radius ceil(3 sigma), replicate
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = pix(i.uv, sz);
                int r = (int)ceil(_Sigma * 3);
                float acc = 0, ws = 0;
                for (int k = -r; k <= r; k++) {
                    float w = exp(-0.5 * k * k / (_Sigma * _Sigma));
                    acc += w * at(_MainTex, float2(clamp(p.x + k, 0, sz.x - 1), p.y), _MainTex_TexelSize).r;
                    ws += w;
                }
                return acc / ws;
            }
            ENDCG }
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = pix(i.uv, sz);
                int r = (int)ceil(_Sigma * 3);
                float acc = 0, ws = 0;
                for (int k = -r; k <= r; k++) {
                    float w = exp(-0.5 * k * k / (_Sigma * _Sigma));
                    acc += w * at(_MainTex, float2(p.x, clamp(p.y + k, 0, sz.y - 1)), _MainTex_TexelSize).r;
                    ws += w;
                }
                return acc / ws;
            }
            ENDCG }

        // 9 thresh: u8(blurred) + u8(grain) - 128 > 118. The grain is laid out on the virtual frame (1200 x 540 half
        // units, left aligned like the ink texture).
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = pix(i.uv, sz);
                float m = floor(at(_MainTex, p, _MainTex_TexelSize).r * 255 + 0.5);
                float2 g = (p + 0.5) / _GrainSize.xy;
                float gr = floor(tex2Dlod(_Grain, float4(g.x, 1 - g.y, 0, 0)).r * 255 + 0.5);
                return m + gr - 128 > 118 ? 1 : 0;
            }
            ENDCG }

        // 10 sharpen: the half mask (bilinear) at native size, > 127
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float v = tex2D(_MainTex, i.uv).r;
                return floor(v * 255 + 0.5) > 127 ? 1 : 0;
            }
            ENDCG }

        // 11 erodeH, 12 erodeV (min over +-_Rad texels, replicate)
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = pix(i.uv, sz);
                int r = (int)_Rad;
                float v = 1;
                for (int k = -r; k <= r; k++) v = min(v, at(_MainTex, float2(clamp(p.x + k, 0, sz.x - 1), p.y), _MainTex_TexelSize).r);
                return v;
            }
            ENDCG }
        Pass { CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = pix(i.uv, sz);
                int r = (int)_Rad;
                float v = 1;
                for (int k = -r; k <= r; k++) v = min(v, at(_MainTex, float2(p.x, clamp(p.y + k, 0, sz.y - 1)), _MainTex_TexelSize).r);
                return v;
            }
            ENDCG }

        // 13 composite onto the screen (premultiplied "over"): ink, the game seen through it, the rim.
        // _MainTex = mask M (native, after the 0.6 blur), _Aux = eroded M, _Game = game layer with alpha.
        Pass {
            Blend One OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 over(float4 dst, float3 c, float a) { return float4(c * a + dst.rgb * (1 - a), a + dst.a * (1 - a)); }
            float4 frag(v2f i) : SV_Target {
                float2 sz = _Native.xy;
                float2 p = pix(i.uv, sz);
                float M = tex2D(_MainTex, i.uv).r;
                float s = sz.y / 1080.0;   // native px per unit
                float2 v = (p + 0.5) / s;  // virtual units, rows down
                float4 o = 0;
                // ink
                float3 ink = tex2Dlod(_Ink, float4(v.x / 2400, 1 - v.y / 1080, 0, 0)).rgb;
                o = over(o, screenColor(ink), M);
                // the game seen through: rows in bands of 6 units pushed sideways, brightened (x * 1.08 + 30)
                if (M > 0 && _Gain > 0) {
                    float yy = floor(v.y / 6) * 6;
                    float sh = round(7 * sin(yy * 0.045 + _Tau * 9) + 3 * sin(yy * 0.13 - _Tau * 6));
                    float2 gp = float2(p.x - sh * s, p.y);
                    if (gp.x >= 0 && gp.x < sz.x) {
                        float4 g = tex2Dlod(_Game, float4((gp.x + 0.5) / sz.x, 1 - (gp.y + 0.5) / sz.y, 0, 0));
                        float3 rgb = min(1, floor(floor(srgbColor(g.rgb) * 255 + 0.5) * 1.08 + 30) / 255);
                        o = over(o, screenColor(rgb), g.a * M * _Gain);
                    }
                }
                // rim: M minus its erosion, shifted by the boil offset
                float2 rq = p - _RimOff.xy;
                float2 ruv = float2((rq.x + 0.5) / sz.x, 1 - (rq.y + 0.5) / sz.y);
                float ring = max(0, tex2D(_MainTex, ruv).r - tex2D(_Aux, ruv).r);
                o = over(o, screenColor(_RimColor.rgb), ring);
                return o;
            }
            ENDCG }
        // 14 fx: the command buffer draws this mesh after the composite.
        Pass {
            Name "fx"
            Blend SrcAlpha OneMinusSrcAlpha
            Cull Off ZWrite Off ZTest Always
            CGPROGRAM
            #pragma vertex fxVert
            #pragma fragment fxFrag
            struct fxInput { float4 vertex : POSITION; float4 color : COLOR; float2 uv : TEXCOORD0; };
            struct fxOutput { float4 pos : SV_POSITION; float4 color : COLOR; float2 uv : TEXCOORD0; };
            fxOutput fxVert(fxInput v) {
                fxOutput o;
                o.pos = float4(v.vertex.x, v.vertex.y * _ProjectionParams.x, 0, 1);
                o.color = float4(screenColor(v.color.rgb), v.color.a);
                o.uv = v.uv;
                return o;
            }
            float4 fxFrag(fxOutput i) : SV_Target {
                float4 c = i.color;
                c.a *= saturate((1 - abs(i.uv.y)) * i.uv.x);
                return c;
            }
            ENDCG
        }
        // 15 washCov: sample each quarter-grid texel centre, using both RG16 channels.
        Pass {
            Name "washCov"
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 p = pix(i.uv, _Work.xy);
                float2 row = (p + 0.5) * _Work.zw;
                float2 uv = float2(row.x, _CovFlipY > 0.5 ? row.y : 1 - row.y);
                float2 n = tex2Dlod(_Normal, float4(uv, 0, 0)).rg;
                float2 s = tex2Dlod(_Subtract, float4(uv, 0, 0)).rg;
                return max(max(n.r, n.g), max(s.r, s.g));
            }
            ENDCG
        }
        // 16 washColor: straight alpha, displayed by a RawImage under the chart.
        Pass {
            Name "washColor"
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float a = floor(saturate(tex2D(_MainTex, i.uv).r) * 255 + 0.5) / 255;
                return float4(screenColor(float3(118, 26, 34) / 255), 0.22 * a);
            }
            ENDCG
        }
        // 17 paper: paper.png is exported without its vignette. The 64x36 mask caches the exact
        // paper.vignette 18 nested ellipses + GaussianBlur(3), enlarged bicubically here.
        Pass {
            Name "paper"
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            sampler2D _Vignette;
            float cubic(float x) {
                x = abs(x);
                return x < 1 ? ((1.5*x-2.5)*x)*x+1 : x < 2 ? ((-.5*x+2.5)*x-4)*x+2 : 0;
            }
            float vignette(float2 row) {
                float2 p = row*float2(64,36)-.5, base = floor(p);
                float sum = 0, ws = 0;
                for (int y = -1; y <= 2; y++) for (int x = -1; x <= 2; x++) {
                    float2 q = base+float2(x,y);
                    // Pillow clips and renormalises the filter at image boundaries.
                    if (q.x < 0 || q.y < 0 || q.x >= 64 || q.y >= 36) continue;
                    float w = cubic(p.x-q.x)*cubic(p.y-q.y);
                    float2 uv = float2((q.x+.5)/64,1-(q.y+.5)/36);
                    sum += tex2Dlod(_Vignette,float4(uv,0,0)).r*w; ws += w;
                }
                return floor(saturate(sum/ws)*255+.5)/255;
            }
            float4 frag(v2f i) : SV_Target {
                float2 row = rowsDown(i.uv);
                float2 v = row*_Native.xy*(1080/_Native.y);
                float3 rgb = floor(tex2Dlod(_MainTex,float4(v.x/2400,1-v.y/1080,0,0)).rgb*255+.5);
                float3 dark = floor(rgb*.93);
                float g = vignette(row);
                return float4(screenColor(floor(lerp(dark,rgb,g)+.5)/255),1);
            }
            ENDCG
        }
        // 18 straight-alpha over (wash, game, FX).
        Pass {
            Name "over"
            Blend SrcAlpha OneMinusSrcAlpha, One OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target { return tex2D(_MainTex,i.uv); }
            ENDCG
        }
        // 19 and 20 are gpu.py's "lz", with point fetches, clipped support and normalised weights.
        Pass {
            Name "lanczosH"
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float sinc(float x) { if (abs(x) < 1e-6) return 1; x *= UNITY_PI; return sin(x)/x; }
            float lz(float x) { x = abs(x); return x < 3 ? sinc(x)*sinc(x/3) : 0; }
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = pix(i.uv,float2(sz.x/2,sz.y));
                float4 acc = 0; float ws = 0;
                for (int k = -5; k <= 6; k++) {
                    float x = 2*p.x+k;
                    if (x < 0 || x >= sz.x) continue;
                    float w = lz((k-.5)/2.0);
                    float4 c = colorAt(float2(x,p.y));
                    acc += w*c; ws += w;
                }
                return floor(saturate(acc/ws)*255+.5)/255;
            }
            ENDCG
        }
        Pass {
            Name "lanczosV"
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float sinc(float x) { if (abs(x) < 1e-6) return 1; x *= UNITY_PI; return sin(x)/x; }
            float lz(float x) { x = abs(x); return x < 3 ? sinc(x)*sinc(x/3) : 0; }
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = pix(i.uv,float2(sz.x,sz.y/2));
                float4 acc = 0; float ws = 0;
                for (int k = -5; k <= 6; k++) {
                    float y = 2*p.y+k;
                    if (y < 0 || y >= sz.y) continue;
                    float w = lz((k-.5)/2.0);
                    acc += w*colorAt(float2(p.x,y)); ws += w;
                }
                float4 r = saturate(acc/ws);
                return r.a > 0 ? float4(saturate(r.rgb/r.a),r.a) : 0;
            }
            ENDCG
        }
        // 21: source is the game's touchBlockRT resized bilinearly to quarter units and blurred
        // separably with sigma=1.5 texels (6 units); coverage never creates light outside M.
        Pass {
            Name "touch"
            Blend SrcAlpha OneMinusSrcAlpha, One OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            sampler2D _TouchMask;
            float4 frag(v2f i) : SV_Target {
                float coverage = tex2D(_MainTex,i.uv).r;
                float M = tex2D(_TouchMask,i.uv).r;
                return float4(screenColor(float3(228,60,56)/255),.45*coverage*M);
            }
            ENDCG
        }
        Pass {
            Name "pen"
            Blend SrcAlpha OneMinusSrcAlpha, One OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex penVert
            #pragma fragment penFrag
            struct penInput { float4 vertex : POSITION; float4 color : COLOR; float2 uv : TEXCOORD0; };
            struct penOutput { float4 pos : SV_POSITION; float4 color : COLOR; float2 uv : TEXCOORD0; };
            penOutput penVert(penInput v) {
                penOutput o;
                o.pos = penPosition(v.vertex);
                o.color = float4(screenColor(v.color.rgb),v.color.a); o.uv = v.uv; return o;
            }
            float4 penFrag(penOutput i) : SV_Target {
                float4 c = i.color;
                c.a *= saturate((1-abs(i.uv.y))*i.uv.x);
                return c;
            }
            ENDCG
        }
        Pass {
            Name "touchUp"
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 sz = _MainTex_TexelSize.zw;
                float2 p = rowsDown(i.uv)*sz-.5, q = floor(p), f = frac(p);
                float a = at(_MainTex,clamp(q,0,sz-1),_MainTex_TexelSize).r;
                float b = at(_MainTex,clamp(q+float2(1,0),0,sz-1),_MainTex_TexelSize).r;
                float c = at(_MainTex,clamp(q+float2(0,1),0,sz-1),_MainTex_TexelSize).r;
                float d = at(_MainTex,clamp(q+1,0,sz-1),_MainTex_TexelSize).r;
                return lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);
            }
            ENDCG
        }
        Pass {
            Name "uiOver"
            Blend SrcAlpha OneMinusSrcAlpha, One OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            float4 frag(v2f i) : SV_Target {
                float2 uv = i.uv;
                #if UNITY_UV_STARTS_AT_TOP
                    if (_MainTex_TexelSize.y < 0) uv.y = 1 - uv.y;
                #endif
                float4 c = tex2D(_MainTex,uv);
                // A transparent camera target stores associated RGB. Unity already handled colour space.
                return c.a > 0 ? float4(c.rgb / c.a,c.a) : 0;
            }
            ENDCG
        }
    }
}
