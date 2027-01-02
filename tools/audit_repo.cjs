#!/usr/bin/env node
'use strict';

/**
 * automotive-network-lab L0 リポジトリ自動監査ツール
 * - Lucivo 4 種図解 & サイドカー JSON 整合監査 (NFR-005 / AGENTS.repo.md 4 章)
 * - 標準ベンチマーク全 7 シナリオ JSON スキーマ・参照整合監査 (FR-012)
 * - ライセンス清浄性監査 (NFR-007)
 * - Markdown 相対ファイルリンク切れ監査 (doc スキル整合)
 */

const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const errors = [];
const warnings = [];

function rel(p) {
  return path.relative(ROOT, p).replace(/\\/g, '/');
}

function walkFiles(dir, predicate, acc = []) {
  if (!fs.existsSync(dir)) return acc;
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) {
      if (['node_modules', 'build', 'work', '.git', 'dist', 'vcpkg_installed'].includes(entry.name)) {
        continue;
      }
      walkFiles(full, predicate, acc);
    } else if (predicate(full, entry.name)) {
      acc.push(full);
    }
  }
  return acc;
}

// 1. Lucivo 4 種図解 & サイドカー JSON 整合監査
function auditProtocols() {
  const protoRoot = path.join(ROOT, 'protocols');
  if (!fs.existsSync(protoRoot)) {
    errors.push('protocols/ ディレクトリが見つかりません');
    return 0;
  }
  const units = fs
    .readdirSync(protoRoot, { withFileTypes: true })
    .filter((d) => d.isDirectory())
    .map((d) => d.name)
    .sort();

  const expectedUnits = [
    'can_uds_doip',
    'someip_avtp',
    'dds_zenoh',
    'sovd_xcp',
    'secoc_pqc',
    'vss_mqtt_uprotocol',
    'grpc_vss',
    'vhal',
  ];
  for (const u of expectedUnits) {
    if (!units.includes(u)) {
      errors.push(`必須プロトコル単体リファレンスが不足しています: protocols/${u}/`);
    }
  }

  for (const unit of units) {
    const unitDir = path.join(protoRoot, unit);
    const readmePath = path.join(unitDir, 'README.md');
    const layoutPath = path.join(unitDir, 'README.lucivo-layout.json');
    const configPath = path.join(unitDir, 'config.example.yaml');

    if (!fs.existsSync(readmePath)) {
      errors.push(`${rel(unitDir)}: README.md が不足しています`);
      continue;
    }
    if (!fs.existsSync(layoutPath)) {
      errors.push(`${rel(unitDir)}: README.lucivo-layout.json が不足しています`);
    }
    if (!fs.existsSync(configPath)) {
      errors.push(`${rel(unitDir)}: config.example.yaml が不足しています`);
    }

    const md = fs.readFileSync(readmePath, 'utf8');
    const fenceRe = /^```(mermaid|plantuml)\s+id=([A-Za-z0-9_-]+)\s+layout=(\.\/[^\s]+)\s*$/gm;
    const foundDiagrams = new Map();
    let m;
    while ((m = fenceRe.exec(md)) !== null) {
      const [, lang, id, layoutRef] = m;
      if (foundDiagrams.has(id)) {
        errors.push(`${rel(readmePath)}: 図 ID が重複しています: ${id}`);
      }
      foundDiagrams.set(id, { lang, layoutRef });
      const resolvedLayout = path.resolve(unitDir, layoutRef);
      if (!fs.existsSync(resolvedLayout)) {
        errors.push(`${rel(readmePath)}: layout 参照先が存在しません: ${layoutRef}`);
      }
    }

    if (foundDiagrams.size < 4) {
      errors.push(
        `${rel(readmePath)}: 4 種図解（id= / layout= 属性付き）が不足しています（検出 ${foundDiagrams.size} 件）`,
      );
    }

    // サイドカー JSON の各 diagram ID が README 側に実在するか検証
    if (fs.existsSync(layoutPath)) {
      try {
        const sidecar = JSON.parse(fs.readFileSync(layoutPath, 'utf8'));
        if (sidecar.v !== 1 || typeof sidecar.diagrams !== 'object' || sidecar.diagrams === null) {
          errors.push(`${rel(layoutPath)}: サイドカー形式が不正です（v=1 / diagrams オブジェクト必須）`);
        } else {
          for (const diagId of Object.keys(sidecar.diagrams)) {
            if (!foundDiagrams.has(diagId)) {
              errors.push(`${rel(layoutPath)}: README.md に存在しない図 ID が含まれています: ${diagId}`);
            }
          }
          if (Object.keys(sidecar.diagrams).length < 3) {
            warnings.push(
              `${rel(layoutPath)}: レイアウト対象図が 3 件未満です（${Object.keys(sidecar.diagrams).length} 件）`,
            );
          }
        }
      } catch (e) {
        errors.push(`${rel(layoutPath)}: JSON パースエラー: ${e.message}`);
      }
    }
  }
  return units.length;
}

// 2. 標準シナリオ JSON スキーマ・参照整合監査
function auditScenarios() {
  const schemaPath = path.join(ROOT, 'tools/schemas/scenario.schema.json');
  const topoDir = path.join(ROOT, 'scenarios/topologies');
  if (!fs.existsSync(schemaPath) || !fs.existsSync(topoDir)) {
    errors.push('シナリオディレクトリまたは scenario.schema.json が見つかりません');
    return 0;
  }

  const schema = JSON.parse(fs.readFileSync(schemaPath, 'utf8'));
  const validTopologies = new Set(schema.properties?.topology_kind?.enum ?? []);
  const validProfiles = new Set(schema.properties?.profile_name?.enum ?? []);

  const files = fs
    .readdirSync(topoDir)
    .filter((f) => f.endsWith('.json'))
    .sort();

  const seenUseCases = new Set();
  for (const file of files) {
    const fullPath = path.join(topoDir, file);
    let sc;
    try {
      sc = JSON.parse(fs.readFileSync(fullPath, 'utf8'));
    } catch (e) {
      errors.push(`${rel(fullPath)}: JSON パースエラー: ${e.message}`);
      continue;
    }
    if (!sc.scenario_id || !sc.title) {
      errors.push(`${rel(fullPath)}: scenario_id または title が空です`);
    }
    if (!validTopologies.has(sc.topology_kind)) {
      errors.push(`${rel(fullPath)}: topology_kind '${sc.topology_kind}' がスキーマ enum 外です`);
    }
    if (!validProfiles.has(sc.profile_name)) {
      errors.push(`${rel(fullPath)}: profile_name '${sc.profile_name}' がスキーマ enum 外です`);
    }
    if (sc.use_case) seenUseCases.add(sc.use_case);

    const nodeIds = new Set();
    if (!Array.isArray(sc.nodes) || sc.nodes.length < 2) {
      errors.push(`${rel(fullPath)}: nodes は 2 件以上必要です`);
    } else {
      for (const n of sc.nodes) {
        if (!n.id || nodeIds.has(n.id)) {
          errors.push(`${rel(fullPath)}: nodes[].id が空または重複しています: ${n.id}`);
        }
        nodeIds.add(n.id);
      }
    }
    if (!Array.isArray(sc.links) || sc.links.length < 1) {
      errors.push(`${rel(fullPath)}: links は 1 件以上必要です`);
    } else {
      for (const l of sc.links) {
        if (!nodeIds.has(l.source) || !nodeIds.has(l.target)) {
          errors.push(
            `${rel(fullPath)}: link '${l.id}' が未定義ノードを参照しています (${l.source} -> ${l.target})`,
          );
        }
        if (l.profile_name && !validProfiles.has(l.profile_name)) {
          errors.push(`${rel(fullPath)}: link '${l.id}' の profile_name が不正です: ${l.profile_name}`);
        }
      }
    }
  }

  for (const uc of ['A-1', 'A-2', 'B-1', 'B-2', 'C-1', 'C-2']) {
    if (!seenUseCases.has(uc)) {
      errors.push(`FR-012 標準ベンチマークユースケースが不足しています: ${uc}`);
    }
  }
  return files.length;
}

// 3. ライセンス清浄性監査 (NFR-007)
function auditLicenseHygiene() {
  const forbiddenFileNames = new Set([
    'mosquitto.exe',
    'windivert.dll',
    'windivert64.sys',
    'windivert32.sys',
  ]);
  const allFiles = walkFiles(ROOT, () => true);
  for (const f of allFiles) {
    const base = path.basename(f).toLowerCase();
    if (forbiddenFileNames.has(base)) {
      errors.push(`NFR-007 違反: GPL/LGPL/禁止バイナリが同梱されています: ${rel(f)}`);
    }
  }

  const vcpkgPath = path.join(ROOT, 'vcpkg.json');
  if (fs.existsSync(vcpkgPath)) {
    const vcpkgText = fs.readFileSync(vcpkgPath, 'utf8');
    if (/"mosquitto"/.test(vcpkgText) || /"open-secoc-lab"/.test(vcpkgText)) {
      errors.push('NFR-007 違反: vcpkg.json に非同梱方針の依存が含まれています');
    }
  }

  // ソースコード内に open-secoc-lab からのコード流用インクルードがないか確認
  const cppFiles = walkFiles(
    path.join(ROOT, 'engine'),
    (f) => f.endsWith('.hpp') || f.endsWith('.cpp') || f.endsWith('.h') || f.endsWith('.c'),
  );
  for (const f of cppFiles) {
    const text = fs.readFileSync(f, 'utf8');
    if (/open-secoc-lab/i.test(text)) {
      errors.push(`NFR-007 違反: ライセンス不在リポジトリ参照がソースにあります: ${rel(f)}`);
    }
  }
}

// 4. E2E シナリオ解説の Lucivo 4 種図解 & サイドカー整合監査
function auditScenarioDocs() {
  const scenDir = path.join(ROOT, 'scenarios');
  const readmePath = path.join(scenDir, 'README.md');
  const layoutPath = path.join(scenDir, 'README.lucivo-layout.json');
  if (!fs.existsSync(readmePath) || !fs.existsSync(layoutPath)) {
    errors.push('scenarios/README.md または scenarios/README.lucivo-layout.json が不足しています');
    return;
  }
  const md = fs.readFileSync(readmePath, 'utf8');
  const fenceRe = /^```(mermaid|plantuml)\s+id=([A-Za-z0-9_-]+)\s+layout=(\.\/[^\s]+)\s*$/gm;
  const foundDiagrams = new Map();
  let m;
  while ((m = fenceRe.exec(md)) !== null) {
    const [, lang, id, layoutRef] = m;
    if (foundDiagrams.has(id)) {
      errors.push(`${rel(readmePath)}: 図 ID が重複しています: ${id}`);
    }
    foundDiagrams.set(id, { lang, layoutRef });
    if (!fs.existsSync(path.resolve(scenDir, layoutRef))) {
      errors.push(`${rel(readmePath)}: layout 参照先が存在しません: ${layoutRef}`);
    }
  }
  if (foundDiagrams.size < 4) {
    errors.push(`${rel(readmePath)}: 4 種図解が不足しています（検出 ${foundDiagrams.size} 件）`);
  }
  try {
    const sidecar = JSON.parse(fs.readFileSync(layoutPath, 'utf8'));
    if (sidecar.v !== 1 || typeof sidecar.diagrams !== 'object' || sidecar.diagrams === null) {
      errors.push(`${rel(layoutPath)}: サイドカー形式が不正です`);
    } else {
      for (const diagId of Object.keys(sidecar.diagrams)) {
        if (!foundDiagrams.has(diagId)) {
          errors.push(`${rel(layoutPath)}: README.md に存在しない図 ID が含まれています: ${diagId}`);
        }
      }
    }
  } catch (e) {
    errors.push(`${rel(layoutPath)}: JSON パースエラー: ${e.message}`);
  }
}

// 5. Markdown 相対リンク切れ監査
function auditMarkdownLinks() {
  const mdFiles = [
    path.join(ROOT, 'README.md'),
    path.join(ROOT, 'release-notes.md'),
    path.join(ROOT, 'AGENTS.repo.md'),
    ...walkFiles(path.join(ROOT, 'doc'), (f) => f.endsWith('.md')),
    ...walkFiles(path.join(ROOT, 'protocols'), (f) => f.endsWith('.md')),
    ...walkFiles(path.join(ROOT, 'scenarios'), (f) => f.endsWith('.md')),
    ...walkFiles(path.join(ROOT, 'samples'), (f) => f.endsWith('.md')),
    ...walkFiles(path.join(ROOT, 'tools'), (f) => f.endsWith('.md')),
  ].filter((f) => fs.existsSync(f));

  const linkRe = /!?\[[^\]]*\]\(([^)\s]+)(?:\s+"[^"]*")?\)/g;
  let checkedLinks = 0;

  for (const mdPath of mdFiles) {
    const raw = fs.readFileSync(mdPath, 'utf8');
    // コードブロック内を除外して誤検知を防ぐ
    const stripped = raw.replace(/^```[\s\S]*?^```/gm, '');
    let m;
    while ((m = linkRe.exec(stripped)) !== null) {
      const target = m[1];
      if (
        target.startsWith('http://') ||
        target.startsWith('https://') ||
        target.startsWith('mailto:') ||
        target.startsWith('#') ||
        target.startsWith('file://')
      ) {
        continue;
      }
      const cleanPath = decodeURIComponent(target.split('#')[0].split('?')[0]);
      if (!cleanPath) continue;
      checkedLinks += 1;
      const resolved = path.resolve(path.dirname(mdPath), cleanPath);
      if (!fs.existsSync(resolved)) {
        errors.push(`${rel(mdPath)}: 相対リンク切れ -> ${target}`);
      }
    }
  }
  return { files: mdFiles.length, links: checkedLinks };
}

// 6. サンプル SVG チャートの基本妥当性監査
function auditSampleSvgs() {
  const samplesDir = path.join(ROOT, 'samples');
  if (!fs.existsSync(samplesDir)) return 0;
  const svgFiles = walkFiles(samplesDir, (f) => f.endsWith('.svg'));
  for (const f of svgFiles) {
    const text = fs.readFileSync(f, 'utf8');
    if (!text.includes('<svg') || !text.includes('</svg>')) {
      errors.push(`${rel(f)}: SVG ルート要素 (<svg>...</svg>) が不完全です`);
    }
    if (/\b(NaN|Infinity)\b/.test(text)) {
      errors.push(`${rel(f)}: SVG 座標・属性に NaN または Infinity が含まれています`);
    }
  }
  return svgFiles.length;
}

const protoCount = auditProtocols();
const scenarioCount = auditScenarios();
auditScenarioDocs();
auditLicenseHygiene();
const mdStats = auditMarkdownLinks();
const svgCount = auditSampleSvgs();

for (const w of warnings) {
  console.warn(`[WARN] ${w}`);
}
for (const e of errors) {
  console.error(`[ERROR] ${e}`);
}

console.log(
  `audit_repo: protocols=${protoCount}, scenarios=${scenarioCount}, markdown_files=${mdStats.files}, relative_links=${mdStats.links}, sample_svgs=${svgCount}, errors=${errors.length}, warnings=${warnings.length}`,
);

if (errors.length > 0) {
  process.exit(1);
}
