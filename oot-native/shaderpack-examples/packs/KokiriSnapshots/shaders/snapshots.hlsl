#include "/lib/world.hlsli"

cbuffer LinkSpanWaterRipple : register(b5) {
    float4 RippleData[2];
};
Texture2D<float4> LinkSpanWaterRippleField : register(t4);

cbuffer LinkSpanWeather : register(b6) {
    float4 WeatherData[4];
};
cbuffer LinkSpanDecals : register(b7) {
    float4 DecalData[97];
};

float DecalShade(float3 surface, float3 normal) {
    float shade = 0.0;
    if (DecalData[0].y != 1.0) return shade;
    [loop] for (int i = 0; i < int(clamp(DecalData[0].x, 0.0, 32.0)); ++i) {
        int mark = 1 + i * 3;
        float4 center = DecalData[mark];
        float4 orientation = DecalData[mark + 1];
        float4 lifetime = DecalData[mark + 2];
        float3 delta = surface - center.xyz;
        float height = dot(delta, orientation.xyz);
        float radial = length(delta - height * orientation.xyz) / max(center.w, 0.01);
        float edge = 1.0 - smoothstep(0.35, 1.0, radial);
        float plane = 1.0 - smoothstep(0.0, max(lifetime.w, 0.01), abs(height));
        float facing = smoothstep(0.5, 0.85, dot(normal, orientation.xyz));
        float contrast = orientation.w == 1.0 ? 0.62 : 0.35;
        shade = max(shade, contrast * saturate(lifetime.y) * edge * plane * facing);
    }
    return shade;
}

float3 WaterWave(float3 eye, float3 surface) {
    float4 info = RippleData[1]; // height, strength, inverse field size, active mode
    float3 ray = surface - eye;
    if (info.w <= 0.0 || info.z <= 0.0 || ray.y >= -0.001) return 0.0;
    float hitT = (info.x - eye.y) / ray.y;
    if (hitT <= 0.0 || hitT > 1.0) return 0.0;
    float2 hit = eye.xz + ray.xz * hitT;
    bool inWater = false;
    [loop] for (int i = 0; i < min(8, int(SceneData[2].y)); ++i) {
        float4 bounds = SceneData[20 + i];
        inWater = inWater || (abs(SceneData[28 + i].x - info.x) < 1.0 &&
                              all(hit >= bounds.xy) && all(hit <= bounds.zw));
    }
    if (!inWater) return 0.0;

    float2 uv = hit * RippleData[0].xy + RippleData[0].zw;
    if (!InsideScreen(uv)) return 0.0;
    uint width, height;
    LinkSpanWaterRippleField.GetDimensions(width, height);
    if (width <= 1 || height <= 1) return 0.0; // A3 neutral 1x1 when the provider is absent.
    int2 texel = min(int2(uv * float2(width, height)), int2(width, height) - 1);
    float3 wave = LinkSpanWaterRippleField.Load(int3(texel, 0)).rgb;
    float light = clamp(dot(wave.yz, float2(-0.7, 0.55)) + wave.x * 0.08, -0.2, 0.25);
    return float3(0.35, 0.65, 0.8) * light * info.y;
}

float4 main(float4 position : SV_Position) : SV_Target {
    int3 pixel = int3(int2(position.xy), 0);
    float4 scene = SceneColor.Load(pixel);
    uint2 size;
    SceneColor.GetDimensions(size.x, size.y);
    float rawDepth = SceneDepth.Load(pixel);
    float distance = ViewDepth(rawDepth);
    float3x3 inverseView = ViewToWorld();
    float3 eye = mul(-View[3].xyz, inverseView);
    float3 surface = eye + mul(ViewPosition(position.xy / size, distance), inverseView);
    float3 normal = SurfaceNormal(surface, eye, distance);

    float3 color = scene.rgb;
    if (rawDepth < 0.999999) {
        float wetness = saturate(WeatherData[0].y);
        float flash = saturate(WeatherData[0].w);
        color *= 1.0 - DecalShade(surface, normal);
        color *= 1.0 - 0.24 * wetness * saturate(normal.y);
        color = lerp(color, float3(0.9, 0.94, 1.0), flash * 0.22);
    }
    color += WaterWave(eye, surface);
    return float4(saturate(color), scene.a);
}
