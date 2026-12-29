#version 440
// The same formula as Grade::apply in grade.cpp.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 light;
    vec4 tone;
    vec4 finish;
    mat4 film;
    vec2 extent;
};
layout(binding = 1) uniform sampler2D source;

const vec3 weights = vec3(.2126, .7152, .0722);

vec3 curve(vec3 value, float contrast) {
    value = clamp(value, 0., 1.);
    vec3 bent = contrast > 0. ? value * value * (3. - 2. * value) : .5 + (value - .5) * .45;
    return mix(value, bent, abs(contrast));
}
vec4 near(float x, float y) {
    return texture(source, qt_TexCoord0 + vec2(x, y) / extent);
}

void main() {
    vec4 pixel = texture(source, qt_TexCoord0);
    if (pixel.a <= 0.) {
        fragColor = vec4(0.);
        return;
    }
    vec3 c = pixel.rgb / pixel.a;
    if (finish.x > 0.) {
        vec4 around = 2. * (near(0., -1.) + near(0., 1.) + near(-1., 0.) + near(1., 0.)) +
                      near(-1., -1.) + near(1., -1.) + near(-1., 1.) + near(1., 1.);
        c = max(c + (c - around.rgb / max(around.a, .004)) * finish.x, 0.);
    }
    c *= light.x * tone.yzw;

    float level = dot(c, weights);
    if (level > 0. && (light.z != 0. || light.w != 0.)) {
        float lit = min(level, 1.), shade = 1. - lit;
        c *= (lit + light.w * lit * shade * shade * shade + light.z * shade * lit * lit * lit) / level;
    }
    c = curve(c, light.y);
    float grey = dot(c, weights);
    c = clamp(grey + (c - grey) * tone.x, 0., 1.);
    c = mix(c, curve((film * vec4(c, 1.)).rgb, finish.z), finish.w);

    float edge = smoothstep(.3, 1., length((2. * qt_TexCoord0 - 1.) * extent / length(extent)));
    c *= 1. - finish.y * edge;
    fragColor = vec4(clamp(c, 0., 1.) * pixel.a, pixel.a) * qt_Opacity;
}
