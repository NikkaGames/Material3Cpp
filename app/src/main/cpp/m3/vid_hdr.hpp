#pragma once

namespace m3::detail {

enum class VidHdr { Off, Pq, Hlg };

// Telegram's hdr2sdr_pq and hdr2sdr_hlg use BT.2446-1 Method A.
inline constexpr char hdr_sdr[] = R"(
uniform int video_hdr;
const vec3 hdr_luma = vec3(0.2627, 0.6780, 0.0593);

vec3 hdr_linear(vec3 rgb) {
    if (video_hdr == 1) {
        vec3 p = pow(rgb, vec3(1.0 / 78.84375));
        return 10.0 * pow(max(p - 0.8359375, 0.0) / (18.8515625 - 18.6875 * p),
                         vec3(1.0 / 0.1593017578125));
    }
    vec3 scene = mix(rgb * rgb / 3.0, (0.28466892 + exp((rgb - 0.55991073) / 0.17883277)) / 12.0,
                     step(0.5, rgb));
    return pow(dot(hdr_luma, scene), 0.2) * scene;
}

vec3 hdr_gamma(vec3 linear) {
    return mix(12.92 * linear, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055,
               step(0.0031308, linear));
}

vec3 video_sdr(vec3 rgb) {
    if (video_hdr == 0) return rgb;
    vec3 prime = hdr_gamma(hdr_linear(clamp(rgb, 0.0, 1.0)));
    float y = dot(hdr_luma, prime);
    if (y <= 0.0) return vec3(0.0);

    const float rho_hdr = 1.0 + 32.0 * pow(0.1, 1.0 / 2.4);
    const float rho_sdr = 1.0 + 32.0 * pow(0.01, 1.0 / 2.4);
    float p = log(1.0 + (rho_hdr - 1.0) * y) / log(rho_hdr);
    float c = p < 0.7399 ? 1.0770 * p : p < 0.9909 ? (-1.1510 * p + 2.7811) * p - 0.6302 : 0.5 * p + 0.5;
    float mapped = (pow(rho_sdr, c) - 1.0) / (rho_sdr - 1.0);
    vec3 chroma = (prime - y) * (mapped / (1.1 * y));
    vec3 signal = mapped - max(0.1 * chroma.r / 1.4746, 0.0) + chroma;
    vec3 linear = mix(signal / 12.92, pow(max((signal + 0.055) / 1.055, 0.0), vec3(2.4)),
                      step(0.04045, signal));
    const mat3 bt709 = mat3(1.6605, -0.1246, -0.0182, -0.5876, 1.1329, -0.1006, -0.0728, -0.0083, 1.1187);
    return hdr_gamma(clamp(bt709 * linear, 0.0, 1.0));
}
)";

} // namespace m3::detail
