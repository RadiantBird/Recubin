cbuffer HighlightUniforms : register(b0, space3) {
    float4 highlightColor;
};

float4 PSMain() : SV_Target0 {
    return highlightColor;
}
