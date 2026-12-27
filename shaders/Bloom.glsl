precision mediump float;
varying vec2 vUV;
uniform sampler2D uTex;
uniform sampler2D uLowTex;
uniform sampler2D uPrevLowTex0;
uniform sampler2D uPrevLowTex1;

// Bloom beneran: soft-threshold di ruang linear + composite exponential-screen.
// Glow jelas, tapi nggak color burn: base nggak digelapin, channel nggak
// clipping sendiri-sendiri (hue tetap), highlight jenuh pelan-pelan ke putih.
void main() {
  vec4 base = texture2D(uTex, vUV);

  // temporal: frame ini paling berat, history cuma buat stabilin glow
  vec3 blur = texture2D(uLowTex, vUV).rgb * 0.55
            + texture2D(uPrevLowTex0, vUV).rgb * 0.30
            + texture2D(uPrevLowTex1, vUV).rgb * 0.15;

  vec3 baseLin = pow(base.rgb, vec3(2.2));
  vec3 blurLin = pow(blur, vec3(2.2));

  // soft knee: cuma bagian terang yang jadi sumber glow, transisinya halus
  float lum = dot(blurLin, vec3(0.2126, 0.7152, 0.0722));
  float knee = smoothstep(0.22, 0.65, lum);
  // jaga saturasi warna glow biar nggak pucat
  vec3 glowCol = max(mix(vec3(lum), blurLin, 1.15), vec3(0.0));
  vec3 glow = glowCol * knee * 1.25;

  // exponential screen: nambah cahaya tanpa pernah clipping / color burn
  vec3 result = 1.0 - (1.0 - baseLin) * exp(-glow);

  gl_FragColor = vec4(pow(result, vec3(1.0 / 2.2)), base.a);
}
