precision mediump float;
varying vec2 vUV;
uniform sampler2D uTex;
uniform vec2 uTexelSize;

// CAS (Contrast Adaptive Sharpening) versi ringan.
// u_sharpness 0.0 = mati, 1.0 = maksimal. Default 0.45 biar tidak
// terlalu kuat / tidak bikin halo di texture low-res SM64.
const float u_sharpness = 0.45;

void main() {
    vec2 p = uTexelSize;

    // a b c
    // d e f
    // g h i
    vec3 b = texture2D(uTex, vUV + vec2( 0.0, -p.y)).rgb;
    vec3 d = texture2D(uTex, vUV + vec2(-p.x,  0.0)).rgb;
    vec3 e = texture2D(uTex, vUV).rgb;
    vec3 f = texture2D(uTex, vUV + vec2( p.x,  0.0)).rgb;
    vec3 h = texture2D(uTex, vUV + vec2( 0.0,  p.y)).rgb;

    // min/max cross + center: daerah kontras tinggi otomatis
    // dapat sharpening lebih kecil (anti halo / anti ringing).
    vec3 mn = min(min(min(b, d), min(f, h)), e);
    vec3 mx = max(max(max(b, d), max(f, h)), e);

    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(0.0001)), 0.0, 1.0));

    // peak -0.125 (lembut) .. -0.2 (maksimal), diskala sharpness
    float peak = -1.0 / mix(8.0, 5.0, u_sharpness);
    vec3 w = amp * peak;

    vec3 result = ((b + d + f + h) * w + e) / (1.0 + 4.0 * w);
    result = clamp(result, 0.0, 1.0);

    gl_FragColor = vec4(result, 1.0);
}
