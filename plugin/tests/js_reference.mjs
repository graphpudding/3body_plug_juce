// Снимает эталон из веб-версии (src/config.js + src/physics.js) для сверки порта
// на C++. Веб-версия удалена — запускать из корня репо на коммите 0e6913a:
//   node plugin/tests/js_reference.mjs > plugin/tests/reference.json
import { buildScenario, SCENARIO_LABELS } from '../../src/config.js';
import { Simulation } from '../../src/physics.js';

const STEPS = 1000, DT = 0.003;
const out = [];
const snap = (bs) => bs.map((b) => ({ m: b.mass, p: [b.position.x, b.position.y, b.position.z], v: [b.velocity.x, b.velocity.y, b.velocity.z], role: b.role }));

// порядок вызовов важен: randomizeSystem увеличивает глобальный seed (1, 2, …)
for (const name of Object.keys(SCENARIO_LABELS)) {
  for (const randomize of [false, true]) {
    const bodies = buildScenario(name, { randomize });
    const sim = new Simulation(bodies, { G: 1, softening: 0.6 });
    sim.setBodies(bodies); // ускорения на старте (обход бага конструктора)
    const initial = snap(sim.bodies);
    const e0 = sim.totalEnergy();
    for (let i = 0; i < STEPS; i++) sim.step(DT);
    out.push({ name, randomize, initial, e0, after: snap(sim.bodies), e1: sim.totalEnergy() });
  }
}
console.log(JSON.stringify(out));
