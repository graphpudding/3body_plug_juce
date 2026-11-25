#pragma once

#include <JuceHeader.h>
#include <vector>

// Быстрая растеризация прямо в пиксели ARGB-картинки: сглаженные тонкие линии
// (алгоритм Ву) и аддитивное наложение bloom. Штатная обводка Path в JUCE для
// сотен колец и длинных линий сетки слишком дорогая (десятки мс на кадр).
namespace raster {

struct Canvas
{
    explicit Canvas (juce::Image::BitmapData& bd)
        : data (bd.data), w (bd.width), h (bd.height), lineStride (bd.lineStride), pixelStride (bd.pixelStride)
    {
        if (bd.pixelFormat == juce::Image::RGB)
        { ir = juce::PixelRGB::indexR; ig = juce::PixelRGB::indexG; ib = juce::PixelRGB::indexB; }
        else
        { ir = juce::PixelARGB::indexR; ig = juce::PixelARGB::indexG; ib = juce::PixelARGB::indexB; }
    }

    juce::uint8* px (int x, int y) const { return data + (size_t) y * (size_t) lineStride + (size_t) x * (size_t) pixelStride; }

    juce::uint8* data;
    int w, h, lineStride, pixelStride;
    int ir = 0, ig = 1, ib = 2;
};

struct RGBA { float r, g, b, a; };

inline RGBA rgba (juce::Colour c)
{
    return { (float) c.getRed(), (float) c.getGreen(), (float) c.getBlue(), c.getFloatAlpha() };
}

// Смешать цвет с непрозрачным пикселем: dst += (src − dst)·a
inline void blend (const Canvas& cv, int x, int y, const RGBA& c, float cover)
{
    if ((unsigned) x >= (unsigned) cv.w || (unsigned) y >= (unsigned) cv.h) return;
    const float a = c.a * cover;
    auto* p = cv.px (x, y);
    auto mix = [a] (juce::uint8& d, float s) { d = (juce::uint8) ((float) d + (s - (float) d) * a); };
    mix (p[cv.ir], c.r);
    mix (p[cv.ig], c.g);
    mix (p[cv.ib], c.b);
}

inline void fill (const Canvas& cv, juce::Colour c)
{
    // первая строка попиксельно, остальные — копией
    for (int x = 0; x < cv.w; ++x)
    {
        auto* p = cv.px (x, 0);
        p[cv.ir] = c.getRed(); p[cv.ig] = c.getGreen(); p[cv.ib] = c.getBlue();
        if (cv.pixelStride == 4) p[juce::PixelARGB::indexA] = 255;
    }
    const size_t rowBytes = (size_t) cv.w * (size_t) cv.pixelStride;
    for (int y = 1; y < cv.h; ++y)
        std::memcpy (cv.px (0, y), cv.px (0, 0), rowBytes);
}

// Отсечение отрезка прямоугольником (Лианг–Барски). false — отрезок снаружи.
inline bool clip (float& x0, float& y0, float& x1, float& y1, float xmin, float ymin, float xmax, float ymax)
{
    float t0 = 0, t1 = 1;
    const float dx = x1 - x0, dy = y1 - y0;
    const float p[4] { -dx, dx, -dy, dy };
    const float q[4] { x0 - xmin, xmax - x0, y0 - ymin, ymax - y0 };
    for (int i = 0; i < 4; ++i)
    {
        if (std::abs (p[i]) < 1e-12f) { if (q[i] < 0) return false; continue; }
        const float t = q[i] / p[i];
        if (p[i] < 0) { if (t > t1) return false; if (t > t0) t0 = t; }
        else          { if (t < t0) return false; if (t < t1) t1 = t; }
    }
    const float nx0 = x0 + t0 * dx, ny0 = y0 + t0 * dy;
    x1 = x0 + t1 * dx; y1 = y0 + t1 * dy;
    x0 = nx0; y0 = ny0;
    return true;
}

// Сглаженная линия толщиной ~1 px (Ву).
inline void line (const Canvas& cv, float x0, float y0, float x1, float y1, const RGBA& c)
{
    if (! clip (x0, y0, x1, y1, 0.0f, 0.0f, (float) cv.w - 1.001f, (float) cv.h - 1.001f))
        return;

    const bool steep = std::abs (y1 - y0) > std::abs (x1 - x0);
    if (steep) { std::swap (x0, y0); std::swap (x1, y1); }
    if (x0 > x1) { std::swap (x0, x1); std::swap (y0, y1); }

    const float dx = x1 - x0;
    const float grad = dx < 1e-6f ? 0.0f : (y1 - y0) / dx;
    auto plot = [&] (int a, int b, float cover)
    {
        if (steep) blend (cv, b, a, c, cover); else blend (cv, a, b, c, cover);
    };

    const int xs = (int) std::floor (x0 + 0.5f), xe = (int) std::floor (x1 + 0.5f);
    float y = y0 + grad * ((float) xs - x0);
    for (int x = xs; x <= xe; ++x)
    {
        const int yi = (int) std::floor (y);
        const float f = y - (float) yi;
        plot (x, yi, 1.0f - f);
        plot (x, yi + 1, f);
        y += grad;
    }
}

// Аддитивно наложить уменьшенную картинку (premultiplied ARGB) на кадр с
// билинейной интерпляцией: dst += src·strength. Только по непустым строкам/столбцам.
inline void addUpscaled (const Canvas& dst, const Canvas& src, float strength)
{
    const int ia = juce::PixelARGB::indexA;
    // границы непустой области в маленькой картинке
    int minX = src.w, maxX = -1, minY = src.h, maxY = -1;
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x)
            if (src.px (x, y)[ia] > 1)
            {
                minX = std::min (minX, x); maxX = std::max (maxX, x);
                minY = std::min (minY, y); maxY = std::max (maxY, y);
            }
    if (maxX < 0) return;

    const float sx = (float) src.w / (float) dst.w, sy = (float) src.h / (float) dst.h;
    const int dx0 = std::max (0, (int) ((float) (minX - 1) / sx)), dx1 = std::min (dst.w - 1, (int) ((float) (maxX + 2) / sx));
    const int dy0 = std::max (0, (int) ((float) (minY - 1) / sy)), dy1 = std::min (dst.h - 1, (int) ((float) (maxY + 2) / sy));
    const int k = (int) (strength * 256.0f);

    // таблицы по столбцам: исходные x0/x1 и вес
    std::vector<int> cx0 ((size_t) (dx1 - dx0 + 1)), cx1 (cx0.size()), cwx (cx0.size());
    for (int x = dx0; x <= dx1; ++x)
    {
        const float fx = std::max (0.0f, ((float) x + 0.5f) * sx - 0.5f);
        const int x0 = std::min ((int) fx, src.w - 1);
        cx0[(size_t) (x - dx0)] = x0;
        cx1[(size_t) (x - dx0)] = std::min (x0 + 1, src.w - 1);
        cwx[(size_t) (x - dx0)] = (int) ((fx - (float) x0) * 256.0f);
    }

    const int sr = juce::PixelARGB::indexR, sg = juce::PixelARGB::indexG, sb = juce::PixelARGB::indexB;
    for (int y = dy0; y <= dy1; ++y)
    {
        const float fy = std::max (0.0f, ((float) y + 0.5f) * sy - 0.5f);
        const int y0 = std::min ((int) fy, src.h - 1), y1 = std::min (y0 + 1, src.h - 1);
        const int wy = (int) ((fy - (float) y0) * 256.0f);
        const juce::uint8* row0 = src.px (0, y0);
        const juce::uint8* row1 = src.px (0, y1);
        auto* out = dst.px (dx0, y);
        for (int x = dx0; x <= dx1; ++x, out += dst.pixelStride)
        {
            const size_t i = (size_t) (x - dx0);
            const juce::uint8* a = row0 + cx0[i] * src.pixelStride; const juce::uint8* b = row0 + cx1[i] * src.pixelStride;
            const juce::uint8* c = row1 + cx0[i] * src.pixelStride; const juce::uint8* d = row1 + cx1[i] * src.pixelStride;
            if ((a[ia] | b[ia] | c[ia] | d[ia]) == 0) continue; // пусто — пропускаем
            const int wx = cwx[i];
            auto ch = [&] (int s, int o)
            {
                const int top = a[s] * (256 - wx) + b[s] * wx;
                const int bot = c[s] * (256 - wx) + d[s] * wx;
                const int v = (((top * (256 - wy) + bot * wy) >> 16) * k) >> 8;
                out[o] = (juce::uint8) std::min (255, out[o] + v);
            };
            ch (sr, dst.ir); ch (sg, dst.ig); ch (sb, dst.ib);
        }
    }
}

} // namespace raster
