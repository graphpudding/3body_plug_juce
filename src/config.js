// ─────────────────────────────────────────────────────────────────────────────
// Сценарии начальных условий.
//
// Тела равноправны — выделенного "центра" нет. Каждый сценарий возвращает массив
// тел с явными position/velocity. Общие правила симметрично применяются ко всем:
//   • recenterCOM  — сдвигаем центр масс в начало координат;
//   • zeroMomentum — вычитаем скорость центра масс из ВСЕХ тел (импульс = 0),
//                    чтобы система не уплывала за кадр.
//
// Масштаб условный: G, массы и расстояния подобраны так, чтобы орбиты были
// компактными и жили практически бесконечно, оставаясь визуально понятными.
// ─────────────────────────────────────────────────────────────────────────────

export const SIM = {
  G: 1,
  softening: 0.6, // смягчение (Plummer), гасит сингулярности при близких пролётах
  dt: 0.003, // фиксированный шаг интегратора
  substeps: 6, // шагов физики за кадр при timeScale = 1
  timeScale: 1,
  trailLength: 260,
  defaultScenario: 'figure8',
};

const DEG = Math.PI / 180;

// ── общие операции над системой (симметричны ко всем телам) ──────────────────

function totalMass(bodies) {
  return bodies.reduce((s, b) => s + b.mass, 0);
}

// Сдвигает все тела так, чтобы центр масс оказался в начале координат.
export function recenterCOM(bodies) {
  const M = totalMass(bodies);
  const c = { x: 0, y: 0, z: 0 };
  for (const b of bodies) { c.x += b.mass * b.position.x; c.y += b.mass * b.position.y; c.z += b.mass * b.position.z; }
  c.x /= M; c.y /= M; c.z /= M;
  for (const b of bodies) { b.position.x -= c.x; b.position.y -= c.y; b.position.z -= c.z; }
  return bodies;
}

// Обнуляет суммарный импульс: вычитает скорость центра масс из КАЖДОГО тела.
export function zeroMomentum(bodies) {
  const M = totalMass(bodies);
  const v = { x: 0, y: 0, z: 0 };
  for (const b of bodies) { v.x += b.mass * b.velocity.x; v.y += b.mass * b.velocity.y; v.z += b.mass * b.velocity.z; }
  v.x /= M; v.y /= M; v.z /= M;
  for (const b of bodies) { b.velocity.x -= v.x; b.velocity.y -= v.y; b.velocity.z -= v.z; }
  return bodies;
}

// Поворот вектора вокруг оси X (наклон орбитальной плоскости).
function rotX({ x, y, z }, i) {
  const c = Math.cos(i), s = Math.sin(i);
  return { x, y: y * c - z * s, z: y * s + z * c };
}

// Сдвигает всю подсистему на dPos по позиции и dVel по скорости (для составных
// конфигураций — например, две двойные системы, летящие друг вокруг друга).
function translateSystem(bodies, dPos, dVel) {
  for (const b of bodies) {
    b.position.x += dPos.x; b.position.y += dPos.y; b.position.z += dPos.z;
    b.velocity.x += dVel.x; b.velocity.y += dVel.y; b.velocity.z += dVel.z;
  }
  return bodies;
}

// Детерминированный ГПСЧ (mulberry32) — чтобы "рой" был одинаковым при сбросе.
function mulberry32(seed) {
  let a = seed >>> 0;
  return () => {
    a |= 0; a = (a + 0x6d2b79f5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

// Круговая орбита лёгкого тела вокруг тяжёлого центра (для иерархических схем).
function orbitAround(center, name, mass, radius, color, r, phaseDeg, inclDeg, G, role = 'carrier') {
  const th = phaseDeg * DEG, incl = inclDeg * DEG;
  const v = Math.sqrt((G * center.mass) / r);
  return {
    name, mass, radius, color, role,
    position: rotX({ x: r * Math.cos(th), y: 0, z: r * Math.sin(th) }, incl),
    velocity: rotX({ x: -v * Math.sin(th), y: 0, z: v * Math.cos(th) }, incl),
  };
}

// Комета-извлекатель: старт в афелии r_apo со скоростью ниже круговой (f" < 1),
// поэтому падает внутрь по эллипсу и на пути пересекает кольца орбитальных тел.
function cometAround(center, name, color, rApo, speedFactor, phaseDeg, inclDeg, G) {
  const b = orbitAround(center, name, 1.0, 0.5, color, rApo, phaseDeg, inclDeg, G, 'extractor');
  b.velocity.x *= speedFactor;
  b.velocity.y *= speedFactor;
  b.velocity.z *= speedFactor;
  return b;
}

// Круговая двойная: два тела вокруг общего барицентра. Плоскость — XZ, наклон incl.
// Возвращает пару, у которой центр масс покоится в начале координат.
function binaryPair(a, b, separation, G, incl = 0) {
  const M = a.mass + b.mass;
  const rRel = separation;
  const vRel = Math.sqrt((G * M) / rRel); // относительная круговая скорость
  const r1 = rRel * (b.mass / M); // плечи от барицентра
  const r2 = rRel * (a.mass / M);
  const v1 = vRel * (b.mass / M);
  const v2 = vRel * (a.mass / M);
  return [
    { ...a, position: rotX({ x: r1, y: 0, z: 0 }, incl), velocity: rotX({ x: 0, y: 0, z: v1 }, incl) },
    { ...b, position: rotX({ x: -r2, y: 0, z: 0 }, incl), velocity: rotX({ x: 0, y: 0, z: -v2 }, incl) },
  ];
}

// ── сценарии ─────────────────────────────────────────────────────────────────

export const SCENARIOS = {
  // Хореография "восьмёрка" (Chenciner–Montgomery): три равные массы гоняются по
  // одной восьмёрке. Периодическая и устойчивая — живёт вечно. Настоящая задача
  // трёх тел без какого-либо центра. Каноничные н.у. для G=1, m=1, масштабируем.
  figure8() {
    const S = 6; // масштаб длины; скорости масштабируем как 1/√S (кеплеровское подобие)
    const vs = 1 / Math.sqrt(S);
    const m = 1, rad = 0.45;
    const P = (x, z) => ({ x: x * S, y: 0, z: z * S });
    const V = (x, z) => ({ x: x * vs, y: 0, z: z * vs });
    return [
      { name: 'Alpha', mass: m, radius: rad, color: [1.0, 0.75, 0.35], role: 'carrier',
        position: P(0.97000436, -0.24308753), velocity: V(0.46620369, 0.43236573) },
      { name: 'Beta', mass: m, radius: rad, color: [0.45, 0.85, 1.0], role: 'extractor',
        position: P(-0.97000436, 0.24308753), velocity: V(0.46620369, 0.43236573) },
      { name: 'Gamma', mass: m, radius: rad, color: [1.0, 0.45, 0.6], role: 'extractor',
        position: P(0, 0), velocity: V(-0.93240737, -0.86473146) },
    ];
  },

  // Двойной пульсар: две равные тяжёлые массы в тесной круговой паре + лёгкое
  // третье тело на широкой орбите вокруг всей пары. Иерархия делает систему
  // долгоживущей, но без "главного" тела — центр это барицентр пары.
  binaryPulsar() {
    const G = SIM.G;
    const pair = binaryPair(
      { name: 'Pulsar A', mass: 500, radius: 1.4, color: [0.6, 0.85, 1.0] },
      { name: 'Pulsar B', mass: 500, radius: 1.4, color: [1.0, 0.7, 0.5] },
      6, G, 0,
    );

    // Третье тело — вокруг барицентра пары (суммарная масса) на большом радиусе.
    const M = pair[0].mass + pair[1].mass;
    const r = 30;
    const incl = 24 * DEG;
    const v = Math.sqrt((G * M) / r);
    pair[0].role = 'carrier';
    pair[1].role = 'carrier';
    const companion = {
      name: 'Companion', mass: 8, radius: 0.7, color: [0.8, 1.0, 0.6], role: 'extractor',
      position: rotX({ x: r, y: 0, z: 0 }, incl),
      velocity: rotX({ x: 0, y: 0, z: v }, incl),
    };
    return [...pair, companion];
  },

  // Иерархическая "звезда + планеты": тяжёлое тело и две лёгкие планеты на
  // наклонённых круговых орбитах. Классическая понятная схема Солнечной системы.
  starPlanets() {
    const G = SIM.G;
    const star = { name: 'Star', mass: 1400, radius: 2.4, color: [1.0, 0.72, 0.28], role: 'carrier',
      position: { x: 0, y: 0, z: 0 }, velocity: { x: 0, y: 0, z: 0 } };
    return [
      star,
      orbitAround(star, 'Planet A', 12, 0.8, [0.36, 0.72, 1.0], 14, 0, 7, G, 'extractor'),
      orbitAround(star, 'Planet B', 26, 1.15, [1.0, 0.42, 0.52], 26, 130, -16, G, 'extractor'),
      cometAround(star, 'Comet', [0.7, 1.0, 0.85], 30, 0.55, 200, 12, G),
    ];
  },

  // Полноценная "солнечная система": звезда + пять планет на разных радиусах и
  // наклонах. Долгоживущая иерархия, читается как классическая схема.
  solarSystem() {
    const G = SIM.G;
    const star = { name: 'Sun', mass: 2200, radius: 2.6, color: [1.0, 0.74, 0.3], role: 'carrier',
      position: { x: 0, y: 0, z: 0 }, velocity: { x: 0, y: 0, z: 0 } };
    return [
      star,
      orbitAround(star, 'Mercury', 4, 0.5, [0.8, 0.7, 0.6], 9, 20, 4, G, 'extractor'),
      orbitAround(star, 'Venus', 10, 0.7, [1.0, 0.85, 0.5], 15, 110, -3, G, 'extractor'),
      orbitAround(star, 'Earth', 12, 0.75, [0.35, 0.7, 1.0], 22, 210, 6, G, 'extractor'),
      orbitAround(star, 'Mars', 8, 0.6, [1.0, 0.45, 0.35], 30, 300, -9, G, 'extractor'),
      orbitAround(star, 'Jupiter', 60, 1.4, [1.0, 0.65, 0.45], 44, 40, 2, G, 'extractor'),
      cometAround(star, 'Comet', [0.7, 1.0, 0.85], 46, 0.5, 150, 18, G),
    ];
  },

  // Две двойные системы, летящие друг вокруг друга (4 тела). Иерархия из двух
  // уровней: тесные пары внутри + широкая взаимная орбита пар.
  doubleBinary() {
    const G = SIM.G;
    const inner = 3.2; // разделение внутри пары
    const Rx = 16; // полудистанция между центрами пар
    const pA = binaryPair(
      { name: 'A1', mass: 220, radius: 1.2, color: [0.5, 0.8, 1.0] },
      { name: 'A2', mass: 180, radius: 1.1, color: [0.4, 1.0, 0.9] },
      inner, G, 10 * DEG,
    );
    const pB = binaryPair(
      { name: 'B1', mass: 200, radius: 1.15, color: [1.0, 0.6, 0.4] },
      { name: 'B2', mass: 200, radius: 1.15, color: [1.0, 0.45, 0.6] },
      inner, G, -18 * DEG,
    );
    const Ma = pA[0].mass + pA[1].mass;
    const Mb = pB[0].mass + pB[1].mass;
    const sep = 2 * Rx;
    const vRel = Math.sqrt((G * (Ma + Mb)) / sep); // взаимная круговая скорость пар
    const vA = vRel * (Mb / (Ma + Mb));
    const vB = vRel * (Ma / (Ma + Mb));
    translateSystem(pA, { x: Rx, y: 0, z: 0 }, { x: 0, y: 0, z: vA });
    translateSystem(pB, { x: -Rx, y: 0, z: 0 }, { x: 0, y: 0, z: -vB });
    pA[0].role = 'carrier'; pA[1].role = 'extractor';
    pB[0].role = 'carrier'; pB[1].role = 'extractor';
    return [...pA, ...pB];
  },

  // Гравитационный рой: тяжёлый центр + N лёгких тел на квазислучайных наклонённых
  // орбитах. Полухаос, но связанный центром — красиво роится, живёт долго.
  swarm() {
    const G = SIM.G;
    const rnd = mulberry32(1337);
    const N = 9;
    const center = { name: 'Core', mass: 2600, radius: 2.6, color: [1.0, 0.8, 0.5], role: 'carrier',
      position: { x: 0, y: 0, z: 0 }, velocity: { x: 0, y: 0, z: 0 } };
    const palette = [
      [0.4, 0.75, 1.0], [1.0, 0.5, 0.6], [0.6, 1.0, 0.7],
      [1.0, 0.8, 0.4], [0.75, 0.6, 1.0], [0.5, 1.0, 0.95],
    ];
    const bodies = [center];
    for (let i = 0; i < N; i++) {
      const r = 8 + rnd() * 34;
      const phase = rnd() * 360;
      const incl = (rnd() * 2 - 1) * 55; // наклоны в широком диапазоне
      const mass = 2 + rnd() * 10;
      const b = orbitAround(center, `m${i + 1}`, mass, 0.45 + mass * 0.02, palette[i % palette.length], r, phase, incl, G);
      b.role = i % 2 === 0 ? 'carrier' : 'extractor'; // чередуем: носители полей и извлекатели
      // лёгкий разброс скорости — вносим хаотичность, не разрушая связанность
      b.velocity.x *= 0.9 + rnd() * 0.25;
      b.velocity.y *= 0.9 + rnd() * 0.25;
      b.velocity.z *= 0.9 + rnd() * 0.25;
      bodies.push(b);
    }
    return bodies;
  },
};

export const SCENARIO_LABELS = {
  figure8: 'Figure-8 (3 equal)',
  binaryPulsar: 'Binary pulsar (3)',
  doubleBinary: 'Double binary (4)',
  starPlanets: 'Star + planets (4)',
  solarSystem: 'Solar system (7)',
  swarm: 'Gravity swarm (10)',
};

// Рандомизация системы: масштабирует массы и слегка разбрасывает позиции.
// Используется галочкой "случайные параметры" — работает для любого сценария.
// Скорости не трогаем, поэтому идеальные орбиты слегка расстраиваются → живее.
let randomSeed = 1;
export function randomizeSystem(bodies) {
  const rnd = mulberry32((randomSeed++ * 2654435761) >>> 0);
  for (const b of bodies) {
    b.mass *= 0.4 + rnd() * 1.8; // масса ×0.4…×2.2
    const jitter = 0.12; // разброс позиции — доля от текущего радиуса
    const r = Math.hypot(b.position.x, b.position.y, b.position.z) || 1;
    b.position.x += (rnd() * 2 - 1) * jitter * r;
    b.position.y += (rnd() * 2 - 1) * jitter * r;
    b.position.z += (rnd() * 2 - 1) * jitter * r;
  }
  return bodies;
}

// Собирает тела сценария и симметрично нормализует систему.
// Каждому телу гарантируется поле role ('carrier' | 'extractor' | 'mute').
export function buildScenario(name = SIM.defaultScenario, { randomize = false } = {}) {
  const make = SCENARIOS[name] ?? SCENARIOS[SIM.defaultScenario];
  let bodies = make();
  for (const b of bodies) if (!b.role) b.role = 'carrier';
  if (randomize) bodies = randomizeSystem(bodies);
  return zeroMomentum(recenterCOM(bodies));
}
