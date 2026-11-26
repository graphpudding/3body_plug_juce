#pragma once

// Ядро симуляции не зависит от JUCE: только числа, фиксированные массивы,
// никаких аллокаций — всё это безопасно вызывать из аудиопотока.

#include <array>
#include <cmath>
#include <cstdint>

namespace tb {

struct Vec3
{
    double x = 0, y = 0, z = 0;

    Vec3 operator+ (const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
    Vec3 operator- (const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
    Vec3 operator* (double s) const      { return { x * s, y * s, z * s }; }
    Vec3& operator+= (const Vec3& o)     { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-= (const Vec3& o)     { x -= o.x; y -= o.y; z -= o.z; return *this; }
    double length() const                { return std::sqrt (x * x + y * y + z * z); }
};

enum class Role : std::uint8_t { Carrier = 0, Extractor = 1, Mute = 2 };

constexpr int kMaxBodies = 16;
constexpr int kDefaultScale = -1; // носитель играет «лад по умолчанию» (параметр)

struct Body
{
    char   name[16] {};
    double mass = 1;
    float  radius = 0.5f;         // визуальный радиус
    float  color[3] { 1, 1, 1 };
    Role   role = Role::Carrier;
    int    scale = kDefaultScale; // индекс лада или kDefaultScale
    int    voidNote = -1;         // 3Body MIDI: нота космоса тела, −1 — общая
    double octaveField = 0;       // 3Body MIDI: радиус поля носителя = одна октава (0 — не задан)

    Vec3 position, velocity, acceleration;
};

struct BodySystem
{
    std::array<Body, kMaxBodies> bodies {};
    int count = 0;

    Body&       operator[] (int i)       { return bodies[(size_t) i]; }
    const Body& operator[] (int i) const { return bodies[(size_t) i]; }
};

} // namespace tb
