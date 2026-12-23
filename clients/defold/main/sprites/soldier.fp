#version 140

// Sprite version of the battle soldier shader: magenta areas of the picture take the tint colour
// of the regiment, everything else keeps its drawn colours (shield, weapon, horse, rim).
in mediump vec2 var_texcoord0;

out vec4 out_fragColor;

uniform mediump sampler2D texture_sampler;
uniform fs_uniforms
{
    mediump vec4 tint;
};

void main()
{
    mediump vec4 t = texture(texture_sampler, var_texcoord0.xy);
    mediump float share = max(0.0, min(t.r, t.b) - t.g);
    mediump vec3 drawn = t.rgb - vec3(share, 0.0, share);
    mediump vec4 tint_pm = vec4(tint.xyz * tint.w, tint.w);
    out_fragColor = vec4(drawn * tint_pm.w + share * tint_pm.rgb, t.a * tint_pm.w);
}
