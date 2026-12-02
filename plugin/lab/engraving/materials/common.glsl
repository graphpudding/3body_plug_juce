// Общее для материалов лаборатории: хэши, шум, бумага.
// Подключается через #include внутри fragment { } — у материала должны быть параметры бумаги:
// paper, pxScale, grain, grainPx, grainSeed, fibers, stains, stainScale.

float h11(float p) { p = fract(p * 0.1031); p *= p + 33.33; p *= p + p; return fract(p); }
float h12(vec2 p) { vec3 p3 = fract(vec3(p.xyx) * 0.1031); p3 += dot(p3, p3.yzx + 33.33); return fract((p3.x + p3.y) * p3.z); }
float h13(vec3 p3) { p3 = fract(p3 * 0.1031); p3 += dot(p3, p3.zyx + 31.32); return fract((p3.x + p3.y) * p3.z); }

float vn2(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(h12(i), h12(i + vec2(1.0, 0.0)), f.x),
               mix(h12(i + vec2(0.0, 1.0)), h12(i + vec2(1.0, 1.0)), f.x), f.y);
}

float vn3(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(mix(h13(i), h13(i + vec3(1, 0, 0)), f.x), mix(h13(i + vec3(0, 1, 0)), h13(i + vec3(1, 1, 0)), f.x), f.y);
    float b = mix(mix(h13(i + vec3(0, 0, 1)), h13(i + vec3(1, 0, 1)), f.x), mix(h13(i + vec3(0, 1, 1)), h13(i + vec3(1, 1, 1)), f.x), f.y);
    return mix(a, b, f.z);
}

// Бумага в точке экрана px (пиксели кадра). grainOut — зерно (−0.5…0.5) для чернил.
// Зерно дрожит от кадра к кадру (grainSeed), волокна и пятна стоят на месте: бумага — это лист.
vec3 paperAt(vec2 px, out float grainOut) {
    float sc = max(materialParams.pxScale, 0.5);
    vec2 g = px / max(materialParams.grainPx * sc, 0.5);
    float seed = materialParams.grainSeed;
    float grain = vn2(g + vec2(h11(seed) * 517.0, h11(seed + 7.0) * 311.0)) - 0.5;
    grain += (h12(floor(g) + seed * 13.7) - 0.5) * 0.6;
    grainOut = grain;

    vec2 q = px / sc;
    float fib = (vn2(vec2(q.x * 0.012, q.y * 0.22)) + 0.5 * vn2(vec2(q.x * 0.03 + 7.0, q.y * 0.45))) / 1.5 - 0.5;

    vec2 sp = px / (getResolution().y * max(materialParams.stainScale, 0.05));
    float st = 0.5 * vn2(sp * 2.0) + 0.25 * vn2(sp * 4.3 + 3.1) + 0.125 * vn2(sp * 9.1 + 7.7) + 0.125 * vn2(sp * 17.0 + 1.3);
    float stain = smoothstep(0.52, 0.8, st) * materialParams.stains;
    float large = (vn2(sp * 0.8 + 11.0) - 0.5) * materialParams.stains * 0.6;

    vec3 c = materialParams.paper * (1.0 + grain * materialParams.grain + fib * materialParams.fibers + large);
    return c * mix(vec3(1.0), vec3(0.86, 0.74, 0.58), stain);
}
