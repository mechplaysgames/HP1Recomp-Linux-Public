#version 330 core
// The launcher's hall. Three pictures of the same room, each lit by one kind of
// light (see art/hall.py), are mixed with live amounts; the Stone, the candle
// flames, the haze and the dust are drawn here.
in vec2 frag;                 // 0..1, from the top left of the window
out vec4 color;

uniform sampler2D night, stone, candles;
uniform vec4 view;            // picture = view.xy + frag * view.zw
uniform float shape;          // window width / height
uniform float time;
uniform vec3 light;           // how much of night, stone and candles
uniform vec4 flame[8];        // x, y, height, how far it burns
uniform float mark[8];        // the candle of the chosen setting
uniform vec4 gem;             // x, y, radius, how brightly it glows
uniform vec4 facet[18];       // the cut of the Stone: planes around its middle
uniform mat3 turn;            // the way it faces now
uniform float flare;          // 0..1 while the game starts
uniform vec3 shade;           // dark behind the text: from where to where it fades, how strong

float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x),
               mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}

vec3 pass_(sampler2D s, vec2 uv, float white) {
    vec3 c = texture(s, uv).rgb;
    return c * c * white;
}

vec3 film(vec3 x) {
    x *= 1.15;
    return pow(clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0), vec3(1.0 / 2.2));
}

// What the Stone reflects and what is seen through it: the window behind, warm
// points of candlelight around, a dark floor.
vec3 around(vec3 d) {
    vec3 c = mix(vec3(0.05, 0.028, 0.022), vec3(0.02, 0.028, 0.06), smoothstep(-0.3, 0.6, d.y));
    c += vec3(0.5, 0.72, 1.35) * pow(max(dot(d, normalize(vec3(0.05, 0.32, 1.0))), 0.0), 26.0) * 1.7;
    float warm = 0.0;
    warm += pow(max(dot(d, normalize(vec3(-0.75, 0.35, -0.35))), 0.0), 60.0);
    warm += pow(max(dot(d, normalize(vec3(0.82, 0.45, -0.12))), 0.0), 60.0);
    warm += pow(max(dot(d, normalize(vec3(-0.3, 0.9, -0.5))), 0.0), 40.0);
    warm += pow(max(dot(d, normalize(vec3(0.45, 0.62, -0.75))), 0.0), 90.0) * 1.6;
    warm += pow(max(dot(d, normalize(vec3(0.1, -0.95, -0.1))), 0.0), 8.0) * 0.12;   // the gold dish
    return c + vec3(1.0, 0.62, 0.28) * warm * (0.5 + 2.6 * light.z);
}

// One ray through the cut Stone. Returns its light and how much of it is hit.
vec4 through(vec2 p) {
    vec3 ro = turn * vec3(p * 0.64, -4.0), rd = turn * normalize(vec3(p * 0.09, 1.0));
    float in_ = -1e9, next = -1e9, out_ = 1e9;
    vec3 n = vec3(0.0);
    for (int i = 0; i < 18; i++) {
        float v = dot(facet[i].xyz, rd), s = facet[i].w - dot(facet[i].xyz, ro);
        if (v < 0.0) {
            float t = s / v;
            if (t > in_) { next = in_; in_ = t; n = facet[i].xyz; }
            else next = max(next, t);
        } else if (v > 1e-5) out_ = min(out_, s / v);
        else if (s < 0.0) return vec4(0.0);
    }
    if (in_ >= out_) return vec4(0.0);
    vec3 hit = (ro + rd * in_) * 2.6;        // cut by hand, so not quite flat
    n = normalize(n + 0.17 * (vec3(noise(hit.xy + hit.z), noise(hit.yz + 7.0 + hit.x), noise(hit.zx + 13.0 + hit.y)) - 0.5));
    float edge = 1.0 - smoothstep(0.0, 0.05, in_ - next);
    mat3 back = transpose(turn);
    float f0 = 0.09 + 0.91 * pow(1.0 - max(dot(-rd, n), 0.0), 5.0);
    vec3 sum = around(back * reflect(rd, n)) * f0 * 0.6;
    vec3 pos = ro + rd * in_, dir = refract(rd, n, 1.0 / 1.62), keep = vec3(1.0 - f0);
    float pulse = gem.w * (1.0 + 7.0 * flare);
    for (int k = 0; k < 6; k++) {
        float best = 1e9;
        vec3 m = vec3(0.0);
        for (int i = 0; i < 18; i++) {
            float v = dot(facet[i].xyz, dir);
            if (v > 1e-4) {
                float t = (facet[i].w - dot(facet[i].xyz, pos)) / v;
                if (t < best) { best = t; m = facet[i].xyz; }
            }
        }
        best = max(best, 0.0);
        // The light inside gathers around the middle and drifts like smoke.
        vec3 mid = pos + dir * best * 0.5;
        float core = exp(-dot(mid, mid) * 3.2);
        float smoke = 0.15 + 1.5 * noise(mid.xy * 3.1 + mid.z * 2.3 + vec2(time * 0.16, -time * 0.11));
        sum += keep * vec3(1.0, 0.035, 0.03) * best * core * smoke * 0.50 * pulse;
        sum += keep * vec3(1.0, 0.30, 0.10) * best * core * core * core * core * smoke * smoke * 0.30 * pulse;
        keep *= exp(-best * vec3(0.16, 3.1, 2.7));
        pos += dir * best;
        vec3 o = refract(dir, -m, 1.62);
        if (dot(o, o) > 0.0) {
            sum += keep * around(back * o) * 0.92;
            keep *= 0.08;
        }
        dir = reflect(dir, m);
    }
    sum += edge * (vec3(0.30, 0.03, 0.025) * (0.25 + 0.45 * pulse) + around(back * reflect(rd, n)) * 0.25);
    return vec4(sum, 1.0);
}

void main() {
    vec2 uv = view.xy + frag * view.zw;
    vec2 q = vec2(uv.x * 2.0, uv.y);         // in heights of the picture
    vec3 c = pass_(night, uv, 1.0) * light.x + pass_(stone, uv, 3.0) * light.y
           + pass_(candles, uv, 3.0) * light.z;

    // Moonlight hanging in the air in front of the window.
    vec2 w = (q - vec2(1.262, 0.36)) * vec2(1.0, 1.25);
    float drift = 0.75 + 0.5 * noise(q * 5.0 + vec2(time * 0.03, time * 0.012));
    c += vec3(0.10, 0.155, 0.34) * exp(-dot(w, w) * 11.0) * 0.20 * drift * light.x;

    // The Stone's glow, and the Stone.
    vec2 g = q - gem.xy;
    float r = length(g) / gem.z, open = 1.0 + 9.0 * flare * flare;
    c += vec3(1.0, 0.05, 0.03) * gem.w * (0.20 * exp(-r * 0.95) + 0.035 * exp(-r * 0.28)) * open * drift;
    if (r < 1.5) {
        vec2 p = g / gem.z * vec2(1.0, -1.0);
        float px = 0.25 * fwidth(p.x);
        vec4 s = through(p + vec2(-px, -px * 0.4)) + through(p + vec2(px * 0.4, -px))
               + through(p + vec2(px, px * 0.4)) + through(p + vec2(-px * 0.4, px));
        s *= 0.25;
        c = c * (1.0 - s.a) + s.rgb;
    }

    for (int i = 0; i < 8; i++) {
        vec2 d = q - flame[i].xy;
        float s = flame[i].z, lit = flame[i].w, fi = float(i);
        float far = dot(d, d) / (s * s);
        if (far > 900.0) continue;
        c += vec3(0.95, 0.9, 0.75) * mark[i] * 0.09 * exp(-far * 0.045);
        if (lit < 0.003) continue;
        float beat = 0.9 + 0.12 * noise(vec2(time * 5.0, fi * 7.0));
        c += vec3(1.0, 0.44, 0.13) * lit * beat * (0.30 * exp(-far * 0.11) + 0.05 * exp(-far * 0.012));
        vec2 p = d / s / (0.35 + 0.65 * lit);
        p.y -= 0.65 * (1.0 / (0.35 + 0.65 * lit) - 1.0);
        float up = clamp((0.62 - p.y) / 1.75, 0.0, 1.0);
        p.x += (noise(vec2(time * 3.2 - p.y, fi * 13.0)) - 0.5) * 0.42 * up;
        float wide = 0.62 * sqrt(up) * pow(1.0 - up, 0.85);
        if (up > 0.0 && up < 1.0) {
            float e = 1.0 - smoothstep(0.35, 1.0, abs(p.x) / max(wide, 1e-3));
            vec3 hot = mix(vec3(0.3, 0.42, 1.2), mix(vec3(2.6, 1.9, 0.95), vec3(2.2, 0.75, 0.16), smoothstep(0.35, 1.0, up)),
                           smoothstep(0.02, 0.2, up));
            c += hot * e * lit * 1.5;
        }
    }

    // Dust, brightest near the Stone and the window.
    for (int k = 0; k < 2; k++) {
        float cell = k == 0 ? 0.075 : 0.13;
        vec2 z = q + vec2(sin(time * 0.05 + float(k)) * 0.05 + time * 0.004, -time * (0.006 + 0.004 * float(k)));
        vec2 id = floor(z / cell);
        vec2 at = (id + 0.2 + 0.6 * vec2(hash(id + float(k)), hash(id + 9.1))) * cell;
        float dot_ = smoothstep(0.0022 + 0.0012 * float(k), 0.0004, length(z - at));
        float seen = max(0.0, sin(time * (0.3 + hash(id) * 0.4) + hash(id + 3.0) * 40.0));
        vec3 by = vec3(0.12, 0.18, 0.36) * exp(-dot(w, w) * 5.0) * light.x + vec3(0.75, 0.10, 0.05) * exp(-r * 0.22) * gem.w * 0.6
                + vec3(0.32, 0.2, 0.09) * light.z * 0.5;
        c += by * dot_ * seen * 0.8;
    }

    // Darker behind the text and at the edges.
    c *= 1.0 - shade.z * (1.0 - smoothstep(shade.x, shade.y, frag.x));
    vec2 v = frag - 0.5;
    c *= 1.0 - 0.75 * smoothstep(0.28, 0.85, dot(v, v) * 1.6);
    c *= 1.0 - 0.35 * smoothstep(0.82, 1.0, frag.y);

    c += vec3(1.0, 0.045, 0.03) * pow(flare, 4.0) * 1.5 * (0.35 + exp(-r * 0.16));
    c = film(c);
    c *= 1.0 - smoothstep(0.86, 1.0, flare);
    color = vec4(c + (hash(gl_FragCoord.xy + fract(time)) - 0.5) / 255.0, 1.0);
}
