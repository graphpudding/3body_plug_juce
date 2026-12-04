#pragma once

// Кадр физики — то, что внешняя симуляция (3Body) отдаёт встроенному синту
// раз в аудиоблок. Только сырые числа в единицах симуляции: всё "музыкальное"
// (нормировка, сглаживание, что во что превращается) делается на стороне синта,
// в PhysicsAnalyzer, — чтобы менять звук, не трогая код симуляции.
//
// Чистый C++17, без аллокаций, можно заполнять в аудиопотоке.

#include <array>

namespace space::link
{

struct PhysicsFrame
{
    // Меняется при любом несовместимом изменении структуры.
    static constexpr int kVersion = 1;
    static constexpr int kMaxBodies = 16;

    enum class Role : int
    {
        Carrier = 0, // носитель поля (в 3Body — tb::Role::Carrier)
        Sounding = 1, // тело, которое играет ноты (tb::Role::Extractor)
        Silent = 2    // летает, но молчит (tb::Role::Mute)
    };

    struct Body
    {
        Role role = Role::Silent;
        double mass = 1.0;
        double position[3] {}; // x, y, z — как tb::Body::position
        double velocity[3] {}; // как tb::Body::velocity
        double acceleration[3] {}; // как tb::Body::acceleration
    };

    int version = kVersion;
    int count = 0;           // сколько тел действительно (0..kMaxBodies); индекс = номер тела в 3Body
    bool paused = false;     // симуляция стоит (Run off / Stop в DAW): тела замерли
    double blockSeconds = 0; // аудиовремя с прошлого кадра, с (размер блока / частота)
    std::array<Body, kMaxBodies> bodies {};
};

} // namespace space::link
