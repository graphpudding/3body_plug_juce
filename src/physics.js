// ─────────────────────────────────────────────────────────────────────────────
// Движок гравитации (не зависит от Babylon — только числа).
//
// Все тела равноправны: сила считается попарно по третьему закону Ньютона,
// никакого выделенного "центрального" тела нет. Это одинаково корректно и для
// иерархической системы "звезда + планеты", и для двойного пульсара, и для
// свободной хаотичной задачи трёх тел.
//
// Интегратор: velocity Verlet / kick-drift-kick (симплектический) — сохраняет
// энергию на длинной дистанции, поэтому орбиты не "раскручиваются" и не падают
// со временем. Гравитация со смягчением по Пламмеру: r² → r² + ε², что убирает
// численный взрыв при близких пролётах тел.
// ─────────────────────────────────────────────────────────────────────────────

export class Simulation {
  constructor(bodies, { G = 1, softening = 0.5 } = {}) {
    this.setBodies(bodies);
    this.G = G;
    this.soft2 = softening * softening;
  }

  setBodies(bodies) {
    this.bodies = bodies.map((b) => ({
      ...b,
      position: { ...b.position },
      velocity: { ...b.velocity },
      acceleration: { x: 0, y: 0, z: 0 },
    }));
    this.time = 0;
    if (this.G !== undefined) this._computeAccelerations();
  }

  _computeAccelerations() {
    const { bodies, G, soft2 } = this;
    for (const b of bodies) {
      b.acceleration.x = 0;
      b.acceleration.y = 0;
      b.acceleration.z = 0;
    }
    for (let i = 0; i < bodies.length; i++) {
      const a = bodies[i];
      for (let j = i + 1; j < bodies.length; j++) {
        const b = bodies[j];
        const dx = b.position.x - a.position.x;
        const dy = b.position.y - a.position.y;
        const dz = b.position.z - a.position.z;
        const r2 = dx * dx + dy * dy + dz * dz + soft2;
        const invR = 1 / Math.sqrt(r2);
        const invR3 = invR / r2; // 1 / r³
        const g = G * invR3;
        // a притягивается к b (масса b), b — к a (масса a).
        a.acceleration.x += g * b.mass * dx;
        a.acceleration.y += g * b.mass * dy;
        a.acceleration.z += g * b.mass * dz;
        b.acceleration.x -= g * a.mass * dx;
        b.acceleration.y -= g * a.mass * dy;
        b.acceleration.z -= g * a.mass * dz;
      }
    }
  }

  // Один шаг фиксированной длины dt.
  step(dt) {
    const { bodies } = this;
    const half = 0.5 * dt;

    // kick (полшага) + drift (полный шаг)
    for (const b of bodies) {
      b.velocity.x += half * b.acceleration.x;
      b.velocity.y += half * b.acceleration.y;
      b.velocity.z += half * b.acceleration.z;
      b.position.x += dt * b.velocity.x;
      b.position.y += dt * b.velocity.y;
      b.position.z += dt * b.velocity.z;
    }

    // новые ускорения + kick (вторые полшага)
    this._computeAccelerations();
    for (const b of bodies) {
      b.velocity.x += half * b.acceleration.x;
      b.velocity.y += half * b.acceleration.y;
      b.velocity.z += half * b.acceleration.z;
    }

    this.time += dt;
  }

  // Барицентр (центр масс) системы — цель камеры/референса.
  centerOfMass() {
    let mx = 0, my = 0, mz = 0, M = 0;
    for (const b of this.bodies) {
      mx += b.mass * b.position.x;
      my += b.mass * b.position.y;
      mz += b.mass * b.position.z;
      M += b.mass;
    }
    return { x: mx / M, y: my / M, z: mz / M };
  }

  // Полная энергия (кин. + потенц.) — индикатор стабильности интегратора.
  totalEnergy() {
    const { bodies, G, soft2 } = this;
    let ke = 0;
    for (const b of bodies) {
      const v2 = b.velocity.x ** 2 + b.velocity.y ** 2 + b.velocity.z ** 2;
      ke += 0.5 * b.mass * v2;
    }
    let pe = 0;
    for (let i = 0; i < bodies.length; i++) {
      for (let j = i + 1; j < bodies.length; j++) {
        const a = bodies[i], b = bodies[j];
        const dx = b.position.x - a.position.x;
        const dy = b.position.y - a.position.y;
        const dz = b.position.z - a.position.z;
        const r = Math.sqrt(dx * dx + dy * dy + dz * dz + soft2);
        pe -= (G * a.mass * b.mass) / r;
      }
    }
    return ke + pe;
  }
}
