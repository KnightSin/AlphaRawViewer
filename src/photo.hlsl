// Coordinates are in device pixels for rendering, and photo pixels for statistics.
cbuffer Settings : register(b0) {
    float4 ndc;
    float gradeSize, displaySize, pixelWidth, padding;
    uint4 crop;
    uint stride;
    uint mapped;
    float2 outputSize;
    float4 mapX, mapY;
};
Texture2D<float4> image : register(t0);
Texture3D<float4> grade : register(t1);
Texture3D<float4> monitor : register(t2);
SamplerState linearClamp : register(s0);
SamplerState imageSampler : register(s1);

struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};
Vertex drawVertex(uint index : SV_VertexID) {
    Vertex v;
    v.uv = float2(index & 1,index >> 1);
    v.position = float4(lerp(ndc.xy,ndc.zw,v.uv),0,1);
    return v;
}

float3 lutUV(float3 rgb,float n) {
    return (saturate(rgb)*(n-1)+0.5)/n;
}
float3 applyGrade(float3 rgb) {
    if (gradeSize>1)
        rgb=grade.SampleLevel(linearClamp,lutUV(rgb,gradeSize),0).rgb;
    return saturate(rgb);
}
float2 projectUV(float2 uv) {
    return float2(dot(float3(uv,1),mapX.xyz),dot(float3(uv,1),mapY.xyz));
}
float4 drawPixel(Vertex v) : SV_Target {
    float2 uv=projectUV(v.uv);
    const float3 backdrop=float3(9,11,14)/255.0;
    float coverage=1;
    if(mapped){
        // One screen-pixel transition along the rotated photo boundary.
        float2 d=min(uv,1-uv)/max(fwidth(uv),1e-8);
        coverage=saturate(min(d.x,d.y)+.5);
        if(coverage==0)return float4(backdrop,1);
    }else if(any(uv<0)||any(uv>1))return float4(backdrop,1);
    float3 rgb=applyGrade(image.Sample(imageSampler,uv).rgb);
    if(displaySize>1)
        rgb=monitor.SampleLevel(linearClamp,lutUV(rgb,displaySize),0).rgb;
    // Do the final quantization explicitly. UNORM hardware can otherwise
    // choose a different tie-breaking rule from the histogram shader.
    float3 quantized=round(saturate(rgb)*255.0)*(1.0/255.0);
    return float4(lerp(backdrop,quantized,coverage),1);
}

#ifdef C2_PASS_histogram
RWStructuredBuffer<uint> bins : register(u0);
groupshared uint counts[1026];
[numthreads(16,16,1)]
void histogram(uint3 tid : SV_DispatchThreadID, uint lane : SV_GroupIndex) {
    for(uint i=lane;i<1026;i+=256) counts[i]=0;
    GroupMemoryBarrierWithGroupSync();
    // Each group covers a 64 x 64 block, amortizing global atomics.
    for(uint y=0;y<4;y++) for(uint x=0;x<4;x++) {
        uint2 xy=crop.xy + (tid.xy*4+uint2(x,y))*stride;
        if(all(xy<crop.zw)) {
            float3 sampleRGB;
            if(mapped)sampleRGB=image.SampleLevel(linearClamp,projectUV((xy+.5)/outputSize),0).rgb;
            else sampleRGB=image.Load(uint3(xy,0)).rgb;
            float3 value=applyGrade(sampleRGB)*255.0;
            uint3 v=(uint3)round(value);
            InterlockedAdd(counts[v.r],1);
            InterlockedAdd(counts[256+v.g],1);
            InterlockedAdd(counts[512+v.b],1);
            // Compute luma from the same quantized channels as the display surface.
            uint luma=(v.r*2126 + v.g*7152 + v.b*722 + 5000)/10000;
            InterlockedAdd(counts[768+luma],1);
            if(all(v<=2)) InterlockedAdd(counts[1024],1);
            if(any(v>=253)) InterlockedAdd(counts[1025],1);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    for(uint j=lane;j<1026;j+=256) {
        uint value=counts[j];
        if (value) InterlockedAdd(bins[j],value);
    }
}
#endif
