#version 140

// One picture for the soldiers of every state: what is magenta in it takes the colour of the node, the
// rest (white rim, weapon, horse) stays as drawn. Nothing else in these pictures has more red and blue
// than green, so the share of magenta survives filtering and soft edges.

in mediump vec2 var_texcoord0;
in mediump vec4 var_color;

out vec4 out_fragColor;

uniform mediump sampler2D texture_sampler;

void main()
{
    mediump vec4 t = texture(texture_sampler, var_texcoord0.xy);
    mediump float share = max(0.0, min(t.r, t.b) - t.g);
    mediump vec3 drawn = t.rgb - vec3(share, 0.0, share);
    out_fragColor = vec4(drawn * var_color.a + share * var_color.rgb, t.a * var_color.a);
}
