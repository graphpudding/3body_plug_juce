// ─────────────────────────────────────────────────────────────────────────────
// Визуализация на Babylon.js: сцена, камера, свет, тела со свечением, следы,
// сетка-референс. Отделено от физики — здесь только рендер.
// ─────────────────────────────────────────────────────────────────────────────

import { Engine } from '@babylonjs/core/Engines/engine';
import { Scene } from '@babylonjs/core/scene';
import { Vector3, Color3, Color4 } from '@babylonjs/core/Maths/math';
import { ArcRotateCamera } from '@babylonjs/core/Cameras/arcRotateCamera';
import { HemisphericLight } from '@babylonjs/core/Lights/hemisphericLight';
import { PointLight } from '@babylonjs/core/Lights/pointLight';
import { CreateSphere } from '@babylonjs/core/Meshes/Builders/sphereBuilder';
import { StandardMaterial } from '@babylonjs/core/Materials/standardMaterial';
import { TrailMesh } from '@babylonjs/core/Meshes/trailMesh';
import { GlowLayer } from '@babylonjs/core/Layers/glowLayer';
import { GridMaterial } from '@babylonjs/materials/grid/gridMaterial';
import { CreateGround } from '@babylonjs/core/Meshes/Builders/groundBuilder';
import { CreateLines } from '@babylonjs/core/Meshes/Builders/linesBuilder';

export function createEngineAndScene(canvas) {
  const engine = new Engine(canvas, true, { preserveDrawingBuffer: true, stencil: true }, true);

  const scene = new Scene(engine);
  scene.clearColor = new Color4(0.02, 0.025, 0.05, 1);

  const camera = new ArcRotateCamera('cam', Math.PI * 0.35, Math.PI * 0.38, 70, Vector3.Zero(), scene);
  camera.attachControl(canvas, true);
  camera.lowerRadiusLimit = 8;
  camera.upperRadiusLimit = 400;
  camera.wheelDeltaPercentage = 0.02;
  camera.minZ = 0.1;

  // Мягкий заполняющий свет, чтобы тела не были угольно-чёрными с теневой стороны.
  const ambient = new HemisphericLight('ambient', new Vector3(0, 1, 0), scene);
  ambient.intensity = 0.28;
  ambient.diffuse = new Color3(0.6, 0.7, 1.0);
  ambient.groundColor = new Color3(0.1, 0.1, 0.2);

  const glow = new GlowLayer('glow', scene);
  glow.intensity = 0.9;

  // Сетка-референс в плоскости барицентра — задаёт масштаб и ориентацию.
  const grid = CreateGround('grid', { width: 200, height: 200, subdivisions: 1 }, scene);
  const gridMat = new GridMaterial('gridMat', scene);
  gridMat.majorUnitFrequency = 5;
  gridMat.gridRatio = 2;
  gridMat.mainColor = new Color3(0.05, 0.07, 0.12);
  gridMat.lineColor = new Color3(0.28, 0.38, 0.6);
  gridMat.opacity = 0.35;
  gridMat.backFaceCulling = false;
  grid.material = gridMat;
  grid.isPickable = false;

  return { engine, scene, camera, glow, grid };
}

// Кольцо-орбита: единичная окружность в плоскости XZ. Радиус задаётся масштабом
// каждый кадр (кольца следуют за орбитальными телами), цвет — по ноте кольца.
export function createRing(scene) {
  const seg = 128;
  const pts = [];
  for (let i = 0; i <= seg; i++) {
    const a = (i / seg) * Math.PI * 2;
    pts.push(new Vector3(Math.cos(a), 0, Math.sin(a)));
  }
  const ring = CreateLines('ring', { points: pts }, scene);
  ring.isPickable = false;
  ring.alpha = 0.7;
  return ring;
}

// Создаёт визуальные объекты (сфера + точечный свет + след) для каждого тела.
// Возвращает массив визуалов, параллельный массиву тел симуляции.
export function createBodyVisuals(scene, glow, bodies, trailLength) {
  return bodies.map((body) => {
    const col = new Color3(body.color[0], body.color[1], body.color[2]);

    const mesh = CreateSphere(`body-${body.name}`, { diameter: body.radius * 2, segments: 24 }, scene);
    mesh.position.set(body.position.x, body.position.y, body.position.z);

    const mat = new StandardMaterial(`mat-${body.name}`, scene);
    mat.diffuseColor = col.scale(0.5);
    mat.emissiveColor = col.scale(0.85); // тела сами светятся — всегда читаемы
    mat.specularColor = new Color3(0.1, 0.1, 0.12);
    mesh.material = mat;

    // Каждое тело подсвечивает соседей — читается как источник (звезда/пульсар).
    const light = new PointLight(`light-${body.name}`, mesh.position.clone(), scene);
    light.diffuse = col;
    light.intensity = 0.6 * Math.min(1.5, body.radius);
    light.range = 120;

    // След — тонкая светящаяся лента истории движения.
    const trail = new TrailMesh(`trail-${body.name}`, mesh, scene, body.radius * 0.28, trailLength, true);
    const trailMat = new StandardMaterial(`trailMat-${body.name}`, scene);
    trailMat.emissiveColor = col;
    trailMat.diffuseColor = new Color3(0, 0, 0);
    trailMat.specularColor = new Color3(0, 0, 0);
    trailMat.alpha = 0.55;
    trail.material = trailMat;

    return { mesh, light, trail };
  });
}
