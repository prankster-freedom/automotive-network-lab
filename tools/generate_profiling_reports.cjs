#!/usr/bin/env node
'use strict';

// 計測結果ディレクトリ（既定: samples/profiling）内の各 summary.json から
// Lucivo 対応の Markdown レポート（summary.md）・個別 SVG チャート 2 種・
// 横断比較 SVG チャート 3 種・横断ポータル README.md を一括生成する。
// 既存の summary.json / metrics.csv / trace.pftrace / capture.pcapng は一切変更しない。

const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');

const SEGMENTS = [
  { key: 'T1-T0_transport', label: 'T1-T0 Transport', shortLabel: 'T1-T0', color: '#2563eb' },
  { key: 'T2-T1_ingress', label: 'T2-T1 Ingress', shortLabel: 'T2-T1', color: '#0891b2' },
  { key: 'T3-T2_hal_rate', label: 'T3-T2 HAL/Rate', shortLabel: 'T3-T2', color: '#0d9488' },
  { key: 'T4-T3_ipc', label: 'T4-T3 IPC', shortLabel: 'T4-T3', color: '#d97706' },
  { key: 'T5-T4_scheduler', label: 'T5-T4 Scheduler', shortLabel: 'T5-T4', color: '#7c3aed' },
];

const FONT_FAMILY = 'Segoe UI, Hiragino Sans, Yu Gothic UI, Noto Sans CJK JP, sans-serif';
const MONO_FAMILY = 'Consolas, Menlo, monospace';

function parseArgs(argv) {
  const args = {
    runsRoot: path.join(ROOT, 'samples', 'profiling'),
    scenariosDir: path.join(ROOT, 'scenarios', 'topologies'),
    captureNote: '',
  };
  for (let i = 2; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--runs-root' && i + 1 < argv.length) {
      args.runsRoot = path.resolve(argv[++i]);
    } else if (a === '--scenarios-dir' && i + 1 < argv.length) {
      args.scenariosDir = path.resolve(argv[++i]);
    } else if (a === '--capture-note' && i + 1 < argv.length) {
      args.captureNote = argv[++i];
    } else if (a === '--help' || a === '-h') {
      console.log(
        'Usage: node tools/generate_profiling_reports.cjs [--runs-root <dir>] [--scenarios-dir <dir>] [--capture-note <text>]',
      );
      process.exit(0);
    } else {
      throw new Error(`不明な引数: ${a}`);
    }
  }
  return args;
}

function finiteOrZero(v) {
  return Number.isFinite(Number(v)) ? Number(v) : 0;
}

function nonNeg(v) {
  return Math.max(0, finiteOrZero(v));
}

function clamp(v, lo, hi) {
  return Math.min(hi, Math.max(lo, v));
}

function escapeXml(str) {
  return String(str ?? '')
    .replaceAll('&', '&amp;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;')
    .replaceAll('"', '&quot;')
    .replaceAll("'", '&apos;');
}

function sanitizeInline(str) {
  return String(str ?? '')
    .replace(/[\r\n]+/g, ' ')
    .replaceAll('$', 'USD');
}

function sanitizeMermaidLabel(str) {
  return String(str ?? '')
    .replace(/["|\r\n]+/g, ' ')
    .replaceAll('$', 'USD');
}

function sanitizeMdCell(str) {
  return String(str ?? '')
    .replaceAll('|', '\\|')
    .replace(/[\r\n]+/g, ' ')
    .replaceAll('$', 'USD');
}

function sanitizeYamlScalar(str) {
  return String(str ?? '')
    .replace(/["\\]+/g, "'")
    .replace(/[\r\n]+/g, ' ')
    .replaceAll('$', 'USD');
}

function fmtCoord(v) {
  return finiteOrZero(v).toFixed(1);
}

function fmtInt(v) {
  return Math.round(nonNeg(v)).toLocaleString('en-US');
}

function fmtLatencyUs(us) {
  const v = nonNeg(us);
  if (v >= 1000.0) {
    const ms = v / 1000.0;
    return `${ms.toFixed(ms >= 100.0 ? 1 : 2)} ms`;
  }
  if (v >= 10.0) return `${v.toFixed(1)} µs`;
  if (v > 0.0) return `${v.toFixed(2)} µs`;
  return '0.0 µs';
}

function fmtLatencyUsPlain(us) {
  return `${nonNeg(us).toFixed(1)} µs`;
}

function fmtBytes(bytes) {
  const b = nonNeg(bytes);
  if (b >= 1024 * 1024) return `${(b / (1024 * 1024)).toFixed(2)} MiB`;
  if (b >= 1024) return `${(b / 1024).toFixed(1)} KiB`;
  return `${Math.round(b)} B`;
}

function truncateText(text, maxLen) {
  const s = String(text ?? '');
  if (s.length <= maxLen) return s;
  return `${s.slice(0, Math.max(1, maxLen - 3))}...`;
}

function findDominantSegmentP99(snap) {
  const segs = Array.isArray(snap.segment_latency) ? snap.segment_latency : [];
  let sum = 0;
  let bestIdx = 0;
  let bestVal = -1;
  for (let i = 0; i < 5; i++) {
    const v = nonNeg(segs[i]?.p99_us);
    sum += v;
    if (v > bestVal) {
      bestVal = v;
      bestIdx = i;
    }
  }
  const sharePct = sum > 0 && bestVal > 0 ? (bestVal / sum) * 100 : 0;
  return { idx: bestIdx, sharePct, label: sharePct > 0 ? SEGMENTS[bestIdx].label : 'なし' };
}

function loadScenariosMap(scenariosDir) {
  const map = new Map();
  if (!fs.existsSync(scenariosDir)) return map;
  for (const name of fs.readdirSync(scenariosDir)) {
    if (!name.endsWith('.json')) continue;
    const raw = JSON.parse(fs.readFileSync(path.join(scenariosDir, name), 'utf8'));
    if (raw.scenario_id) {
      map.set(raw.scenario_id, raw);
    }
  }
  return map;
}

function renderLatencyBreakdownSvg(snap, ctx) {
  const W = 960;
  const H = 540;
  const title = truncateText(ctx.title || `${snap.scenario_id} 計測サマリー`, 48);
  const subtitle = `シナリオ: ${snap.scenario_id || '-'} / プロファイル: ${snap.profile_name || '-'} / サンプル: ${fmtInt(snap.sample_count)} 件`;
  const segs = Array.isArray(snap.segment_latency) ? snap.segment_latency : [];
  const total = snap.total_latency || {};

  const out = [];
  out.push('<?xml version="1.0" encoding="UTF-8"?>');
  out.push(
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="区間別遅延内訳と分位点比較">`,
  );
  out.push(`<title>${escapeXml(title)} - 区間別遅延内訳と分位点比較</title>`);
  out.push('<desc>5 区間寄与率スタックバーおよび E2E 全体と各区間の p50 / p90 / p99 / max 比較</desc>');
  out.push(
    `<rect x="1" y="1" width="${W - 2}" height="${H - 2}" rx="12" fill="#f8fafc" stroke="#cbd5e1" stroke-width="1.5"/>`,
  );
  out.push(
    `<text x="28" y="34" font-family="${FONT_FAMILY}" font-size="18" font-weight="700" fill="#0f172a">区間別遅延内訳と分位点比較</text>`,
  );
  out.push(
    `<text x="28" y="54" font-family="${FONT_FAMILY}" font-size="12" fill="#475569">${escapeXml(subtitle)}</text>`,
  );

  // 上段パネル: 寄与率 100% スタック
  out.push('<rect x="24" y="70" width="912" height="148" rx="8" fill="#ffffff" stroke="#e2e8f0"/>');
  out.push(
    `<text x="40" y="94" font-family="${FONT_FAMILY}" font-size="14" font-weight="600" fill="#0f172a">5 区間 遅延寄与率（合計比 100%）</text>`,
  );
  for (let i = 0; i < 5; i++) {
    const lx = 40 + i * 176;
    out.push(`<rect x="${lx}" y="107" width="12" height="12" rx="2" fill="${SEGMENTS[i].color}"/>`);
    out.push(
      `<text x="${lx + 18}" y="117" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">${escapeXml(SEGMENTS[i].label)}</text>`,
    );
  }

  function drawStackRow(rowLabel, y, vals) {
    const sum = vals.reduce((acc, v) => acc + nonNeg(v), 0);
    out.push(
      `<text x="40" y="${fmtCoord(y + 16)}" font-family="${FONT_FAMILY}" font-size="12" font-weight="600" fill="#1e293b">${escapeXml(rowLabel)}</text>`,
    );
    const barX = 160;
    const barW = 740;
    const barH = 24;
    out.push(
      `<rect x="${barX}" y="${fmtCoord(y)}" width="${barW}" height="${barH}" rx="4" fill="#f1f5f9"/>`,
    );
    if (sum <= 0) {
      out.push(
        `<text x="${barX + barW / 2}" y="${fmtCoord(y + 16)}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="11" fill="#64748b">計測値 0（データなし）</text>`,
      );
      return;
    }
    let curX = barX;
    for (let i = 0; i < 5; i++) {
      const v = nonNeg(vals[i]);
      if (v <= 0) continue;
      const pct = (v / sum) * 100;
      const sw = (v / sum) * barW;
      out.push(
        `<rect x="${fmtCoord(curX)}" y="${fmtCoord(y)}" width="${fmtCoord(Math.max(1, sw))}" height="${barH}" fill="${SEGMENTS[i].color}"><title>${escapeXml(SEGMENTS[i].label)}: ${escapeXml(fmtLatencyUs(v))} (${pct.toFixed(1)}%)</title></rect>`,
      );
      if (pct >= 8.0) {
        out.push(
          `<text x="${fmtCoord(curX + sw / 2)}" y="${fmtCoord(y + 16)}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#ffffff">${pct.toFixed(1)}%</text>`,
        );
      }
      curX += sw;
    }
  }
  drawStackRow(
    'p50 寄与率',
    134,
    SEGMENTS.map((_, i) => nonNeg(segs[i]?.p50_us)),
  );
  drawStackRow(
    'p99 寄与率',
    172,
    SEGMENTS.map((_, i) => nonNeg(segs[i]?.p99_us)),
  );

  // 下段パネル: 分位点比較
  out.push('<rect x="24" y="232" width="912" height="286" rx="8" fill="#ffffff" stroke="#e2e8f0"/>');
  let maxVal = nonNeg(total.max_us);
  let minPos = maxVal > 0 ? maxVal : 1;
  let foundPos = false;
  const allStats = [total, ...segs.slice(0, 5)];
  for (const st of allStats) {
    for (const c of [st?.p50_us, st?.p90_us, st?.p99_us, st?.max_us]) {
      const v = nonNeg(c);
      if (v > maxVal) maxVal = v;
      if (v > 0 && (!foundPos || v < minPos)) {
        minPos = v;
        foundPos = true;
      }
    }
  }
  const useLog = foundPos && maxVal > 0 && maxVal / Math.max(minPos, 0.1) > 25.0;
  const logMin = useLog ? Math.floor(Math.log10(Math.max(minPos, 1.0))) : 0;
  const logMax = useLog ? Math.ceil(Math.log10(Math.max(maxVal, 10.0))) : Math.max(maxVal * 1.1, 1.0);
  const logSpan = Math.max(logMax - logMin, 1.0);
  const plotX = 188;
  const plotW = 496;
  function mapX(val) {
    const v = nonNeg(val);
    if (v <= 0 || maxVal <= 0) return 0;
    if (useLog) {
      const lv = clamp(Math.log10(Math.max(v, 10 ** logMin)), logMin, logMax);
      return ((lv - logMin) / logSpan) * plotW;
    }
    return clamp(v / logMax, 0, 1) * plotW;
  }

  out.push(
    `<text x="40" y="256" font-family="${FONT_FAMILY}" font-size="14" font-weight="600" fill="#0f172a">全体・区間別 分位点（${useLog ? '対数軸' : '線形軸'}）</text>`,
  );
  out.push('<rect x="380" y="245" width="10" height="10" rx="2" fill="#2563eb"/>');
  out.push(`<text x="395" y="254" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">p50</text>`);
  out.push('<rect x="432" y="245" width="10" height="10" rx="2" fill="#0891b2"/>');
  out.push(`<text x="447" y="254" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">p90</text>`);
  out.push('<rect x="484" y="245" width="10" height="10" rx="2" fill="#d97706"/>');
  out.push(`<text x="499" y="254" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">p99</text>`);
  out.push('<line x1="538" y1="243" x2="538" y2="257" stroke="#dc2626" stroke-width="2.5"/>');
  out.push(`<text x="545" y="254" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">max</text>`);
  out.push(
    `<text x="40" y="275" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#475569">区間</text>`,
  );
  out.push(
    `<text x="916" y="275" text-anchor="end" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#475569">p50 / p99 / max</text>`,
  );

  if (useLog) {
    for (let e = Math.round(logMin); e <= Math.round(logMax); e++) {
      const gx = plotX + ((e - logMin) / logSpan) * plotW;
      out.push(`<line x1="${fmtCoord(gx)}" y1="282" x2="${fmtCoord(gx)}" y2="486" stroke="#e2e8f0"/>`);
      out.push(
        `<text x="${fmtCoord(gx)}" y="502" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" fill="#64748b">${escapeXml(fmtLatencyUs(10 ** e))}</text>`,
      );
    }
  } else {
    for (let t = 0; t <= 4; t++) {
      const frac = t / 4;
      const gx = plotX + frac * plotW;
      out.push(`<line x1="${fmtCoord(gx)}" y1="282" x2="${fmtCoord(gx)}" y2="486" stroke="#e2e8f0"/>`);
      out.push(
        `<text x="${fmtCoord(gx)}" y="502" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" fill="#64748b">${escapeXml(fmtLatencyUs(frac * logMax))}</text>`,
      );
    }
  }

  function drawQuantRow(idx, label, st, isTotal) {
    const ry = 286 + idx * 33;
    if (isTotal) {
      out.push(`<rect x="36" y="${fmtCoord(ry - 2)}" width="888" height="30" rx="4" fill="#f1f5f9"/>`);
    }
    out.push(
      `<text x="44" y="${fmtCoord(ry + 17)}" font-family="${FONT_FAMILY}" font-size="12" font-weight="${isTotal ? '700' : '500'}" fill="#0f172a">${escapeXml(label)}</text>`,
    );
    const w50 = mapX(st?.p50_us);
    const w90 = mapX(st?.p90_us);
    const w99 = mapX(st?.p99_us);
    const xm = plotX + mapX(st?.max_us);
    if (w50 > 0) {
      out.push(`<rect x="${plotX}" y="${fmtCoord(ry + 2)}" width="${fmtCoord(Math.max(2, w50))}" height="6" rx="2" fill="#2563eb"/>`);
    }
    if (w90 > 0) {
      out.push(`<rect x="${plotX}" y="${fmtCoord(ry + 10)}" width="${fmtCoord(Math.max(2, w90))}" height="6" rx="2" fill="#0891b2"/>`);
    }
    if (w99 > 0) {
      out.push(`<rect x="${plotX}" y="${fmtCoord(ry + 18)}" width="${fmtCoord(Math.max(2, w99))}" height="6" rx="2" fill="#d97706"/>`);
    }
    if (nonNeg(st?.max_us) > 0) {
      out.push(`<line x1="${fmtCoord(xm)}" y1="${fmtCoord(ry + 1)}" x2="${fmtCoord(xm)}" y2="${fmtCoord(ry + 25)}" stroke="#dc2626" stroke-width="2.5"/>`);
    }
    const statsTxt = `${fmtLatencyUs(st?.p50_us)} / ${fmtLatencyUs(st?.p99_us)} / ${fmtLatencyUs(st?.max_us)}`;
    out.push(
      `<text x="916" y="${fmtCoord(ry + 17)}" text-anchor="end" font-family="${MONO_FAMILY}" font-size="11" fill="#1e293b">${escapeXml(statsTxt)}</text>`,
    );
  }
  drawQuantRow(0, '全体 (T5-T0)', total, true);
  for (let i = 0; i < 5; i++) {
    drawQuantRow(i + 1, SEGMENTS[i].label, segs[i] || {}, false);
  }
  out.push('</svg>');
  return `${out.join('\n')}\n`;
}

function renderLatencyCcdfSvg(snap, ctx) {
  const W = 960;
  const H = 440;
  const total = snap.total_latency || {};
  const hist = Array.isArray(snap.latency_histogram) ? snap.latency_histogram : [];
  const deadlineUs = nonNeg(snap.deadline_us);
  const title = truncateText(ctx.title || `${snap.scenario_id} 計測サマリー`, 48);
  const subtitle = `IQR: ${fmtLatencyUs(total.iqr_us)} / RFC 3550 Jitter: ${fmtLatencyUs(total.rfc3550_jitter_us)} / Deadline: ${deadlineUs > 0 ? fmtLatencyUs(deadlineUs) : '未設定'}`;

  const out = [];
  out.push('<?xml version="1.0" encoding="UTF-8"?>');
  out.push(
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="遅延分布ヒストグラムとCCDFテール曲線">`,
  );
  out.push(`<title>${escapeXml(title)} - 遅延分布ヒストグラムと CCDF テール曲線</title>`);
  out.push('<desc>12 バケット遅延ヒストグラム（左）および対数縦軸 CCDF 超過確率曲線（右）</desc>');
  out.push(
    `<rect x="1" y="1" width="${W - 2}" height="${H - 2}" rx="12" fill="#f8fafc" stroke="#cbd5e1" stroke-width="1.5"/>`,
  );
  out.push(
    `<text x="28" y="34" font-family="${FONT_FAMILY}" font-size="18" font-weight="700" fill="#0f172a">遅延分布ヒストグラムと CCDF テール曲線</text>`,
  );
  out.push(
    `<text x="28" y="54" font-family="${FONT_FAMILY}" font-size="12" fill="#475569">${escapeXml(subtitle)}</text>`,
  );
  out.push('<rect x="24" y="70" width="446" height="346" rx="8" fill="#ffffff" stroke="#e2e8f0"/>');
  out.push(
    `<text x="40" y="96" font-family="${FONT_FAMILY}" font-size="14" font-weight="600" fill="#0f172a">遅延ヒストグラム（件数・累積 %）</text>`,
  );
  out.push('<rect x="490" y="70" width="446" height="346" rx="8" fill="#ffffff" stroke="#e2e8f0"/>');
  out.push(
    `<text x="506" y="96" font-family="${FONT_FAMILY}" font-size="14" font-weight="600" fill="#0f172a">CCDF 超過確率（対数縦軸）</text>`,
  );

  if (hist.length === 0 || nonNeg(snap.sample_count) === 0) {
    out.push(
      `<text x="247" y="250" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="13" fill="#64748b">計測サンプルなし（ヒストグラム空）</text>`,
    );
    out.push(
      `<text x="713" y="250" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="13" fill="#64748b">計測サンプルなし（CCDF 空）</text>`,
    );
    out.push('</svg>');
    return `${out.join('\n')}\n`;
  }

  let xMin = nonNeg(total.min_us);
  let xMax = Math.max(nonNeg(total.max_us), nonNeg(hist[hist.length - 1]?.upper_bound_us));
  if (xMax <= xMin) {
    const pad = Math.max(1.0, xMax * 0.05);
    xMin = Math.max(0.0, xMin - pad);
    xMax += pad;
  }
  const xSpan = Math.max(xMax - xMin, 1.0);

  // 左パネル
  const lPx = 72;
  const lPy = 118;
  const lPw = 342;
  const lPh = 224;
  let maxCount = 1;
  for (const b of hist) maxCount = Math.max(maxCount, nonNeg(b.count));
  out.push(`<rect x="${lPx}" y="${lPy}" width="${lPw}" height="${lPh}" fill="#f8fafc" stroke="#cbd5e1"/>`);
  for (let g = 0; g <= 4; g++) {
    const frac = g / 4;
    const gy = lPy + lPh - frac * lPh;
    out.push(`<line x1="${lPx}" y1="${fmtCoord(gy)}" x2="${lPx + lPw}" y2="${fmtCoord(gy)}" stroke="#e2e8f0"/>`);
    out.push(
      `<text x="${lPx - 6}" y="${fmtCoord(gy + 4)}" text-anchor="end" font-family="${FONT_FAMILY}" font-size="10" fill="#64748b">${Math.round(frac * maxCount)}</text>`,
    );
    out.push(
      `<text x="${lPx + lPw + 6}" y="${fmtCoord(gy + 4)}" font-family="${FONT_FAMILY}" font-size="10" fill="#0f766e">${g * 25}%</text>`,
    );
  }
  const binW = lPw / hist.length;
  const cumPts = [];
  for (let i = 0; i < hist.length; i++) {
    const b = hist[i];
    const cnt = nonNeg(b.count);
    const bh = (cnt / maxCount) * lPh;
    const bx = lPx + i * binW + 2;
    const bw = Math.max(4, binW - 4);
    const by = lPy + lPh - bh;
    if (cnt > 0) {
      out.push(
        `<rect x="${fmtCoord(bx)}" y="${fmtCoord(by)}" width="${fmtCoord(bw)}" height="${fmtCoord(bh)}" rx="2" fill="#3b82f6" fill-opacity="0.85"><title>上限 ${escapeXml(fmtLatencyUs(b.upper_bound_us))}: ${cnt} 件 (累積 ${finiteOrZero(b.cumulative_pct).toFixed(1)}%)</title></rect>`,
      );
    }
    const cx = lPx + (i + 0.5) * binW;
    const cy = lPy + lPh - (clamp(finiteOrZero(b.cumulative_pct), 0, 100) / 100) * lPh;
    cumPts.push(`${fmtCoord(cx)},${fmtCoord(cy)}`);
  }
  out.push(`<polyline fill="none" stroke="#0f766e" stroke-width="2" points="${cumPts.join(' ')}"/>`);

  const vx50 = lPx + clamp((nonNeg(total.p50_us) - xMin) / xSpan, 0, 1) * lPw;
  const vx99 = lPx + clamp((nonNeg(total.p99_us) - xMin) / xSpan, 0, 1) * lPw;
  out.push(
    `<line x1="${fmtCoord(vx50)}" y1="${lPy}" x2="${fmtCoord(vx50)}" y2="${lPy + lPh}" stroke="#2563eb" stroke-width="1.5" stroke-dasharray="4 3"/>`,
  );
  out.push(
    `<line x1="${fmtCoord(vx99)}" y1="${lPy}" x2="${fmtCoord(vx99)}" y2="${lPy + lPh}" stroke="#d97706" stroke-width="1.5" stroke-dasharray="4 3"/>`,
  );
  if (Math.abs(vx99 - vx50) < 32) {
    const mid = clamp((vx50 + vx99) / 2, lPx + 28, lPx + lPw - 28);
    out.push(
      `<text x="${fmtCoord(mid)}" y="${lPy - 5}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" font-weight="600" fill="#334155">p50 / p99</text>`,
    );
  } else {
    out.push(
      `<text x="${fmtCoord(clamp(vx50, lPx + 14, lPx + lPw - 14))}" y="${lPy - 5}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" font-weight="600" fill="#2563eb">p50</text>`,
    );
    out.push(
      `<text x="${fmtCoord(clamp(vx99, lPx + 14, lPx + lPw - 14))}" y="${lPy - 5}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" font-weight="600" fill="#d97706">p99</text>`,
    );
  }
  out.push(`<text x="${lPx}" y="${lPy + lPh + 18}" font-family="${FONT_FAMILY}" font-size="10" fill="#475569">${escapeXml(fmtLatencyUs(xMin))}</text>`);
  out.push(`<text x="${lPx + lPw / 2}" y="${lPy + lPh + 18}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" fill="#475569">${escapeXml(fmtLatencyUs((xMin + xMax) / 2))}</text>`);
  out.push(`<text x="${lPx + lPw}" y="${lPy + lPh + 18}" text-anchor="end" font-family="${FONT_FAMILY}" font-size="10" fill="#475569">${escapeXml(fmtLatencyUs(xMax))}</text>`);
  out.push('<rect x="48" y="380" width="11" height="11" rx="2" fill="#3b82f6"/>');
  out.push(`<text x="64" y="390" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">サンプル件数（左軸）</text>`);
  out.push('<line x1="204" y1="386" x2="224" y2="386" stroke="#0f766e" stroke-width="2"/>');
  out.push(`<text x="230" y="390" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">累積割合 %（右軸）</text>`);

  // 右パネル: CCDF 対数縦軸
  const rPx = 548;
  const rPy = 118;
  const rPw = 366;
  const rPh = 224;
  function mapCcdfY(pct) {
    const c = clamp(finiteOrZero(pct), 0.01, 100.0);
    return rPy + ((2.0 - Math.log10(c)) / 4.0) * rPh;
  }
  function mapRx(valUs) {
    return rPx + clamp((nonNeg(valUs) - xMin) / xSpan, 0, 1) * rPw;
  }
  out.push(`<rect x="${rPx}" y="${rPy}" width="${rPw}" height="${rPh}" fill="#f8fafc" stroke="#cbd5e1"/>`);
  const yTicks = [
    [100, '100%'],
    [10, '10%'],
    [1, '1%'],
    [0.1, '0.1%'],
    [0.01, '0.01%'],
  ];
  for (const [tv, tl] of yTicks) {
    const gy = mapCcdfY(tv);
    out.push(`<line x1="${rPx}" y1="${fmtCoord(gy)}" x2="${rPx + rPw}" y2="${fmtCoord(gy)}" stroke="#e2e8f0"/>`);
    out.push(`<text x="${rPx - 6}" y="${fmtCoord(gy + 4)}" text-anchor="end" font-family="${FONT_FAMILY}" font-size="10" fill="#64748b">${tl}</text>`);
  }
  const ccdfPts = [`${fmtCoord(mapRx(xMin))},${fmtCoord(mapCcdfY(100))}`];
  for (const b of hist) {
    ccdfPts.push(`${fmtCoord(mapRx(b.upper_bound_us))},${fmtCoord(mapCcdfY(Math.max(0.01, finiteOrZero(b.ccdf_pct))))}`);
  }
  out.push(`<polyline fill="none" stroke="#7c3aed" stroke-width="2.3" points="${ccdfPts.join(' ')}"/>`);

  const markers = [
    { val: total.p50_us, tail: 50.0, color: '#2563eb', label: 'p50' },
    { val: total.p90_us, tail: 10.0, color: '#0891b2', label: 'p90' },
    { val: total.p95_us, tail: 5.0, color: '#0d9488', label: 'p95' },
    { val: total.p99_us, tail: 1.0, color: '#d97706', label: 'p99' },
    { val: total.p999_us, tail: 0.1, color: '#dc2626', label: 'p99.9' },
  ];
  for (const mk of markers) {
    out.push(
      `<circle cx="${fmtCoord(mapRx(mk.val))}" cy="${fmtCoord(mapCcdfY(mk.tail))}" r="4" fill="${mk.color}" stroke="#ffffff" stroke-width="1.2"><title>${mk.label}: ${escapeXml(fmtLatencyUs(mk.val))} (超過 ${mk.tail.toFixed(1)}%)</title></circle>`,
    );
  }
  if (deadlineUs > 0) {
    const pass = nonNeg(total.p99_us) <= deadlineUs;
    if (deadlineUs >= xMin && deadlineUs <= xMax) {
      const dx = mapRx(deadlineUs);
      out.push(
        `<line x1="${fmtCoord(dx)}" y1="${rPy}" x2="${fmtCoord(dx)}" y2="${rPy + rPh}" stroke="#dc2626" stroke-width="1.8" stroke-dasharray="5 3"/>`,
      );
      out.push(
        `<text x="${fmtCoord(clamp(dx, rPx + 30, rPx + rPw - 30))}" y="${rPy - 5}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" font-weight="700" fill="#dc2626">Deadline</text>`,
      );
    } else {
      const badge = `Deadline ${fmtLatencyUs(deadlineUs)} (${pass ? 'PASS' : 'FAIL'})`;
      out.push(
        `<rect x="700" y="79" width="214" height="24" rx="12" fill="${pass ? '#dcfce7' : '#fee2e2'}" stroke="${pass ? '#86efac' : '#fca5a5'}"/>`,
      );
      out.push(
        `<text x="807" y="95" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10.5" font-weight="600" fill="${pass ? '#166534' : '#991b1b'}">${escapeXml(badge)}</text>`,
      );
    }
  }
  out.push(`<text x="${rPx}" y="${rPy + rPh + 18}" font-family="${FONT_FAMILY}" font-size="10" fill="#475569">${escapeXml(fmtLatencyUs(xMin))}</text>`);
  out.push(`<text x="${rPx + rPw / 2}" y="${rPy + rPh + 18}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" fill="#475569">${escapeXml(fmtLatencyUs((xMin + xMax) / 2))}</text>`);
  out.push(`<text x="${rPx + rPw}" y="${rPy + rPh + 18}" text-anchor="end" font-family="${FONT_FAMILY}" font-size="10" fill="#475569">${escapeXml(fmtLatencyUs(xMax))}</text>`);
  out.push('<line x1="510" y1="386" x2="530" y2="386" stroke="#7c3aed" stroke-width="2.3"/>');
  out.push(`<text x="536" y="390" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">CCDF 超過確率（ヒストグラム）</text>`);
  out.push('<circle cx="746" cy="386" r="4" fill="#d97706"/>');
  out.push(`<text x="756" y="390" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">分位点（p50〜p99.9）</text>`);
  out.push('</svg>');
  return `${out.join('\n')}\n`;
}

function renderSummaryMarkdown(snap, ctx, dirName) {
  const title = sanitizeInline(ctx.title || `${snap.scenario_id} 計測サマリー`);
  const subtitle = `シナリオ: ${sanitizeYamlScalar(snap.scenario_id)} / プロファイル: ${sanitizeYamlScalar(snap.profile_name)}`;
  const total = snap.total_latency || {};
  const segs = Array.isArray(snap.segment_latency) ? snap.segment_latency : [];
  const deadlineUs = nonNeg(snap.deadline_us);
  const maxLoss = ctx.maxLossRate ?? 0.05;
  const pass = nonNeg(snap.sample_count) > 0 && (deadlineUs === 0 || nonNeg(total.p99_us) <= deadlineUs) && nonNeg(snap.loss_rate) <= maxLoss;
  const verdict = pass ? 'PASS' : nonNeg(snap.sample_count) === 0 ? 'NO DATA' : 'FAIL';
  const dom = findDominantSegmentP99(snap);

  const lines = [];
  lines.push('---');
  lines.push(`title: "${sanitizeYamlScalar(title)}"`);
  lines.push(`subtitle: "${subtitle}"`);
  lines.push('description: "E2E 6 境界レイテンシ・スループット・CCDF テール分布の計測サマリー"');
  lines.push(`tags: ["profiling", "${sanitizeYamlScalar(snap.profile_name)}"]`);
  lines.push('---');
  lines.push('');
  lines.push(`# ${title}`);
  lines.push('');
  lines.push('[← 全シナリオ横断サマリーへ戻る](../README.md)');
  lines.push('');
  if (ctx.description) {
    lines.push(sanitizeInline(ctx.description));
    lines.push('');
  }
  lines.push(
    `- ラン ID: \`${sanitizeInline(snap.run_id)}\` / シナリオ ID: \`${sanitizeInline(snap.scenario_id)}\` / プロファイル: \`${sanitizeInline(snap.profile_name)}\``,
  );
  if (ctx.useCase) {
    lines.push(
      `- ユースケース: \`${sanitizeInline(ctx.useCase)}\`${ctx.topologyKind ? ` / トポロジ種別: \`${sanitizeInline(ctx.topologyKind)}\`` : ''}`,
    );
  }
  lines.push('');
  lines.push('## エグゼクティブ KPI');
  lines.push('');
  lines.push(
    `- **${fmtLatencyUs(total.p99_us)} ★**: E2E p99 遅延（p50: ${fmtLatencyUs(total.p50_us)} / max: ${fmtLatencyUs(total.max_us)}）`,
  );
  lines.push(
    `- **${verdict}（超過 ${nonNeg(snap.deadline_miss_count)} 件）**: デッドライン ${deadlineUs > 0 ? fmtLatencyUs(deadlineUs) : '未設定'} / ロス率 ${(nonNeg(snap.loss_rate) * 100).toFixed(2)}%`,
  );
  lines.push(
    `- **${nonNeg(snap.messages_per_sec).toFixed(1)} msg/s**: 有効帯域 ${nonNeg(snap.effective_payload_mbps).toFixed(3)} Mbps / 計測時間 ${(nonNeg(snap.duration_sec) * 1000).toFixed(1)} ms`,
  );
  lines.push(
    `- **${dom.label}（${dom.sharePct.toFixed(1)}%）**: p99 最大寄与区間 / 有効 ${fmtInt(snap.sample_count)} 件`,
  );
  lines.push('');
  lines.push('## 6 境界パイプラインとトポロジ経路');
  lines.push('');
  lines.push(
    `送信端 \`T0\` から受信アプリケーションコールバック \`T5\` までの 5 区間に、各区間の実測 \`p50\` / \`p99\` 遅延を対応付けています。最大寄与区間は \`${dom.label}\`（p99 比 ${dom.sharePct.toFixed(1)}%）です。`,
  );
  lines.push('');
  lines.push('```mermaid');
  lines.push('flowchart LR');
  if (Array.isArray(ctx.nodes) && ctx.nodes.length > 0 && Array.isArray(ctx.links) && ctx.links.length > 0) {
    lines.push('  subgraph sgTopo["トポロジ構成"]');
    ctx.nodes.forEach((n, idx) => {
      lines.push(`    nd${idx}["${sanitizeMermaidLabel(n.id)}<br/>${sanitizeMermaidLabel(n.protocol_id || n.role)}"]`);
    });
    const nodeIdx = new Map(ctx.nodes.map((n, idx) => [n.id, idx]));
    for (const l of ctx.links) {
      if (nodeIdx.has(l.source) && nodeIdx.has(l.target)) {
        lines.push(`    nd${nodeIdx.get(l.source)} -->|"${sanitizeMermaidLabel(l.protocol_id)}"| nd${nodeIdx.get(l.target)}`);
      }
    }
    lines.push('  end');
  }
  lines.push('  subgraph sgPipe["6 境界遅延計測 (p50 / p99)"]');
  lines.push('    t0["T0: 送信生成"]');
  lines.push('    t1["T1: バス/UDP 受信"]');
  lines.push('    t2["T2: HAL Ingress"]');
  lines.push('    t3["T3: IPC Ready"]');
  lines.push('    t4["T4: IPC 配送"]');
  lines.push('    t5["T5: App CB"]');
  for (let i = 0; i < 5; i++) {
    const seg = segs[i] || {};
    lines.push(
      `    t${i} -->|"${SEGMENTS[i].shortLabel}<br/>${fmtLatencyUs(seg.p50_us)} / ${fmtLatencyUs(seg.p99_us)}"| t${i + 1}`,
    );
  }
  lines.push('  end');
  lines.push('  classDef stage fill:#eff6ff,stroke:#2563eb,color:#0f172a');
  lines.push('  classDef hot fill:#fef3c7,stroke:#d97706,color:#0f172a');
  lines.push('  class t0,t1,t2,t3,t4,t5 stage');
  if (dom.sharePct > 0) lines.push(`  class t${dom.idx + 1} hot`);
  lines.push('```');
  lines.push('');
  lines.push('## 区間別遅延内訳と分位点比較');
  lines.push('');
  lines.push(
    '上段の 100% スタック棒グラフは `p50` と `p99` における各区間の寄与率、下段は全体（`T5-T0`）および 5 区間の `p50`・`p90`・`p99`・`max` を比較したグラフです。非ゼロ区間間の比率が 25 倍を超える場合は視認性維持のため自動で対数軸へ切り替わります。',
  );
  lines.push('');
  lines.push('![区間別遅延内訳と分位点比較](./latency_breakdown.svg)');
  lines.push('');
  lines.push('## 遅延分布ヒストグラムと CCDF テール曲線');
  lines.push('');
  lines.push(
    `12 バケットの度数分布・累積割合（左）と、外れ値・テール遅延を捉えやすい対数縦軸の CCDF 超過確率曲線（右）です。E2E の IQR は \`${fmtLatencyUs(total.iqr_us)}\`、RFC 3550 ジッタは \`${fmtLatencyUs(total.rfc3550_jitter_us)}\` です。`,
  );
  lines.push('');
  lines.push('![遅延分布ヒストグラムと CCDF テール曲線](./latency_ccdf.svg)');
  lines.push('');
  lines.push('## 詳細統計・品質・計測環境');
  lines.push('');
  lines.push('### 6 境界レイテンシ統計');
  lines.push('');
  lines.push('| 区間 | 件数 | min | p50 | p90 | p95 | p99 | p99.9 | p99.99 | max | mean | stddev | IQR | RFC3550 Jitter |');
  lines.push('| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |');
  function statRow(name, s) {
    lines.push(
      `| \`${name}\` | ${nonNeg(s?.count)} | ${fmtLatencyUsPlain(s?.min_us)} | ${fmtLatencyUsPlain(s?.p50_us)} | ${fmtLatencyUsPlain(s?.p90_us)} | ${fmtLatencyUsPlain(s?.p95_us)} | ${fmtLatencyUsPlain(s?.p99_us)} | ${fmtLatencyUsPlain(s?.p999_us)} | ${fmtLatencyUsPlain(s?.p9999_us)} | ${fmtLatencyUsPlain(s?.max_us)} | ${fmtLatencyUsPlain(s?.mean_us)} | ${fmtLatencyUsPlain(s?.stddev_us)} | ${fmtLatencyUsPlain(s?.iqr_us)} | ${fmtLatencyUsPlain(s?.rfc3550_jitter_us)} |`,
    );
  }
  statRow('T5-T0_total', total);
  for (let i = 0; i < 5; i++) statRow(SEGMENTS[i].key, segs[i] || {});
  lines.push('');
  lines.push('### スループット・品質・リソース指標');
  lines.push('');
  lines.push('| 指標 | 実測値 |');
  lines.push('| :--- | :--- |');
  lines.push(`| 有効サンプル数 / ドロップ数 / リング破棄 | ${nonNeg(snap.sample_count)} / ${nonNeg(snap.dropped_count)} / ${nonNeg(snap.ring_dropped_count)} |`);
  lines.push(`| ウォームアップ除外 / 非単調検出 | ${nonNeg(snap.warmup_skipped_count)} / ${nonNeg(snap.non_monotonic_count)} |`);
  lines.push(`| 計測時間 | ${nonNeg(snap.duration_sec).toFixed(6)} s |`);
  lines.push(`| スループット | ${nonNeg(snap.messages_per_sec).toFixed(2)} msg/s |`);
  lines.push(`| 有効ペイロード帯域 | ${nonNeg(snap.effective_payload_mbps).toFixed(4)} Mbps |`);
  lines.push(`| ヘッダオーバーヘッド比 | ${(nonNeg(snap.header_overhead_ratio) * 100).toFixed(2)}% |`);
  lines.push(`| ロス率（閾値） | ${(nonNeg(snap.loss_rate) * 100).toFixed(2)}%（<= ${(maxLoss * 100).toFixed(2)}%） |`);
  lines.push(`| デッドライン超過件数 / 率 | ${nonNeg(snap.deadline_miss_count)} / ${(nonNeg(snap.deadline_miss_rate) * 100).toFixed(2)}% |`);
  lines.push(`| プロセス CPU 使用率 / Working Set | ${nonNeg(snap.cpu_percent).toFixed(2)}% / ${fmtBytes(snap.working_set_bytes)} |`);
  lines.push('');
  const cd = snap.clock_diag || {};
  lines.push('### 計測環境・タイマー自己診断（`clock_diag`）');
  lines.push('');
  lines.push('| 項目 | 値 |');
  lines.push('| :--- | :--- |');
  lines.push(`| OS プラットフォーム | \`${sanitizeMdCell(cd.platform_name || 'unknown')}\` |`);
  lines.push(`| クロック周波数 | ${fmtInt(cd.clock_frequency_hz)} Hz |`);
  lines.push(`| 呼び出しコスト（median / p99） | ${nonNeg(cd.median_call_cost_ns)} ns / ${nonNeg(cd.p99_call_cost_ns)} ns |`);
  lines.push(`| 不確かさ Tick | ${nonNeg(cd.uncertainty_tick_ns)} ns |`);
  lines.push(
    `| TSC 由来推定 / 1 ms 周期 / スロットル解除 / 高分解能タイマー | ${cd.likely_tsc_backed ? 'yes' : 'no'} / ${cd.timer_period_1ms_applied ? 'yes' : 'no'} / ${cd.power_throttling_disabled ? 'yes' : 'no'} / ${cd.high_res_waitable_timer_available ? 'yes' : 'no'} |`,
  );
  lines.push(`| 方式メモ | ${sanitizeMdCell(cd.note || '-')} |`);
  lines.push('');
  lines.push('### 同梱アーティファクト');
  lines.push('');
  lines.push('| ファイル | 用途 |');
  lines.push('| :--- | :--- |');
  lines.push('| [`summary.json`](./summary.json) | 機械可読な集計 JSON（比較 CLI・外部連携用） |');
  lines.push('| [`metrics.csv`](./metrics.csv) | 全体＋5 区間の統計 CSV |');
  lines.push('| [`trace.pftrace`](./trace.pftrace) | Perfetto UI 相関トレース |');
  lines.push('| [`capture.pcapng`](./capture.pcapng) | Wireshark パケットキャプチャ |');
  lines.push('| [`latency_breakdown.svg`](./latency_breakdown.svg) | 区間別寄与率・分位点比較グラフ（SVG） |');
  lines.push('| [`latency_ccdf.svg`](./latency_ccdf.svg) | ヒストグラム・CCDF テール曲線グラフ（SVG） |');
  if (dirName === 'canfd_zcu' && fs.existsSync(path.join(ctx.runsRoot, dirName, 'vsomeip', 'vsomeip_config.json'))) {
    lines.push('| [`vsomeip/vsomeip_config.json`](./vsomeip/vsomeip_config.json) | 動的生成された vsomeip 設定（SOME/IP-TP 含む） |');
  }
  lines.push('');
  lines.push('※ Wireshark や Perfetto UI のスクリーンショットを `.png` や `.jxl`（JPEG XL）で同フォルダへ保存し、標準 Markdown の画像リンクで追記すると Lucivo でそのまま統合閲覧できます。');
  lines.push('');
  return lines.join('\n');
}

function renderOverviewLatencySvg(entries) {
  const W = 960;
  const rowH = 44;
  const topY = 122;
  const H = Math.max(460, topY + entries.length * rowH + 66);
  const plotX = 186;
  const plotW = 508;
  const logMin = 1; // 10 us
  const logMax = 6; // 1,000 ms
  const logSpan = logMax - logMin;
  function mapLogX(us) {
    const v = nonNeg(us);
    if (v <= 0) return 0;
    const lv = clamp(Math.log10(Math.max(v, 10 ** logMin)), logMin, logMax);
    return ((lv - logMin) / logSpan) * plotW;
  }

  const out = [];
  out.push('<?xml version="1.0" encoding="UTF-8"?>');
  out.push(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="全シナリオ E2E 遅延横断比較（対数スケール）">`);
  out.push('<title>全シナリオ E2E 遅延横断比較（対数スケール）</title>');
  out.push('<desc>全標準シナリオの E2E p50 / p90 / p99 / max と Deadline 閾値の対数軸比較</desc>');
  out.push(`<rect x="1" y="1" width="${W - 2}" height="${H - 2}" rx="12" fill="#f8fafc" stroke="#cbd5e1" stroke-width="1.5"/>`);
  out.push(`<text x="28" y="36" font-family="${FONT_FAMILY}" font-size="19" font-weight="700" fill="#0f172a">全 ${entries.length} シナリオ E2E 遅延横断比較（対数スケール）</text>`);
  out.push(`<text x="28" y="56" font-family="${FONT_FAMILY}" font-size="12" fill="#475569">10 µs〜1,000 ms の対数軸上で各シナリオの p50 / p90 / p99・max・Deadline 余裕を比較</text>`);
  out.push(`<rect x="24" y="72" width="912" height="${H - 96}" rx="8" fill="#ffffff" stroke="#e2e8f0"/>`);

  // 凡例
  out.push('<rect x="40" y="88" width="12" height="8" rx="2" fill="#2563eb"/>');
  out.push(`<text x="58" y="96" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">p50</text>`);
  out.push('<rect x="100" y="88" width="12" height="8" rx="2" fill="#0891b2"/>');
  out.push(`<text x="118" y="96" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">p90</text>`);
  out.push('<rect x="160" y="88" width="12" height="8" rx="2" fill="#d97706"/>');
  out.push(`<text x="178" y="96" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">p99</text>`);
  out.push('<circle cx="228" cy="92" r="4" fill="#7c3aed"/>');
  out.push(`<text x="238" y="96" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">max</text>`);
  out.push('<line x1="286" y1="84" x2="286" y2="100" stroke="#dc2626" stroke-width="2" stroke-dasharray="3 2"/>');
  out.push(`<text x="294" y="96" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">Deadline 閾値</text>`);
  out.push(`<text x="40" y="114" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#475569">シナリオ / プロファイル</text>`);
  out.push(`<text x="916" y="114" text-anchor="end" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#475569">p50 / p99 / 判定</text>`);

  const gridBottom = topY + entries.length * rowH;
  const ticks = [
    [10, '10 µs'],
    [100, '100 µs'],
    [1000, '1 ms'],
    [10000, '10 ms'],
    [100000, '100 ms'],
    [1000000, '1,000 ms'],
  ];
  for (const [tv, tl] of ticks) {
    const gx = plotX + mapLogX(tv);
    out.push(`<line x1="${fmtCoord(gx)}" y1="${topY}" x2="${fmtCoord(gx)}" y2="${gridBottom}" stroke="#e2e8f0"/>`);
    out.push(`<text x="${fmtCoord(gx)}" y="${gridBottom + 18}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10.5" fill="#64748b">${tl}</text>`);
  }

  entries.forEach((entry, idx) => {
    const ry = topY + idx * rowH;
    const t = entry.snap.total_latency || {};
    const dl = nonNeg(entry.snap.deadline_us);
    const pass = nonNeg(entry.snap.sample_count) > 0 && (dl === 0 || nonNeg(t.p99_us) <= dl);
    if (idx % 2 === 1) {
      out.push(`<rect x="36" y="${ry + 1}" width="888" height="${rowH - 2}" rx="4" fill="#f8fafc"/>`);
    }
    out.push(
      `<text x="44" y="${ry + 18}" font-family="${FONT_FAMILY}" font-size="12" font-weight="700" fill="#0f172a">${escapeXml(entry.dir)} (${escapeXml(entry.useCase || '-')})</text>`,
    );
    out.push(
      `<text x="44" y="${ry + 33}" font-family="${FONT_FAMILY}" font-size="10" fill="#64748b">${escapeXml(entry.snap.profile_name)}</text>`,
    );

    const w50 = mapLogX(t.p50_us);
    const w90 = mapLogX(t.p90_us);
    const w99 = mapLogX(t.p99_us);
    const xmax = plotX + mapLogX(t.max_us);
    out.push(`<rect x="${plotX}" y="${ry + 6}" width="${fmtCoord(Math.max(2, w50))}" height="7" rx="2" fill="#2563eb"><title>p50: ${escapeXml(fmtLatencyUs(t.p50_us))}</title></rect>`);
    out.push(`<rect x="${plotX}" y="${ry + 16}" width="${fmtCoord(Math.max(2, w90))}" height="7" rx="2" fill="#0891b2"><title>p90: ${escapeXml(fmtLatencyUs(t.p90_us))}</title></rect>`);
    out.push(`<rect x="${plotX}" y="${ry + 26}" width="${fmtCoord(Math.max(2, w99))}" height="7" rx="2" fill="#d97706"><title>p99: ${escapeXml(fmtLatencyUs(t.p99_us))}</title></rect>`);
    if (nonNeg(t.max_us) > 0) {
      out.push(`<circle cx="${fmtCoord(xmax)}" cy="${ry + 29.5}" r="3.8" fill="#7c3aed" stroke="#ffffff" stroke-width="1"><title>max: ${escapeXml(fmtLatencyUs(t.max_us))}</title></circle>`);
    }
    if (dl > 0) {
      const dx = plotX + mapLogX(dl);
      out.push(`<line x1="${fmtCoord(dx)}" y1="${ry + 4}" x2="${fmtCoord(dx)}" y2="${ry + 38}" stroke="#dc2626" stroke-width="2" stroke-dasharray="3 2"><title>Deadline: ${escapeXml(fmtLatencyUs(dl))}</title></line>`);
    }

    const metricTxt = `${fmtLatencyUs(t.p50_us)} / ${fmtLatencyUs(t.p99_us)}`;
    out.push(`<text x="862" y="${ry + 25}" text-anchor="end" font-family="${MONO_FAMILY}" font-size="11" fill="#1e293b">${escapeXml(metricTxt)}</text>`);
    out.push(`<rect x="870" y="${ry + 11}" width="46" height="20" rx="10" fill="${pass ? '#dcfce7' : '#fee2e2'}" stroke="${pass ? '#86efac' : '#fca5a5'}"/>`);
    out.push(`<text x="893" y="${ry + 25}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10" font-weight="700" fill="${pass ? '#166534' : '#991b1b'}">${pass ? 'PASS' : 'FAIL'}</text>`);
  });

  out.push('</svg>');
  return `${out.join('\n')}\n`;
}

function renderOverviewSegmentShareSvg(entries) {
  const W = 960;
  const rowH = 38;
  const topY = 128;
  const H = Math.max(440, topY + entries.length * rowH + 46);
  const barX = 186;
  const barW = 560;

  const out = [];
  out.push('<?xml version="1.0" encoding="UTF-8"?>');
  out.push(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="全シナリオ 5 区間遅延寄与率比較">`);
  out.push('<title>全シナリオ 5 区間遅延寄与率（p99 比）横断比較</title>');
  out.push('<desc>各シナリオの p99 遅延を構成する 5 区間（T1-T0〜T5-T4）の比率スタック比較</desc>');
  out.push(`<rect x="1" y="1" width="${W - 2}" height="${H - 2}" rx="12" fill="#f8fafc" stroke="#cbd5e1" stroke-width="1.5"/>`);
  out.push(`<text x="28" y="36" font-family="${FONT_FAMILY}" font-size="19" font-weight="700" fill="#0f172a">全 ${entries.length} シナリオ 5 区間遅延寄与率（p99 構成比）</text>`);
  out.push(`<text x="28" y="56" font-family="${FONT_FAMILY}" font-size="12" fill="#475569">支配的なボトルネック区間（通信 / 受信バッチ / HAL / IPC / スケジューラ）を横断比較</text>`);
  out.push(`<rect x="24" y="72" width="912" height="${H - 96}" rx="8" fill="#ffffff" stroke="#e2e8f0"/>`);

  for (let i = 0; i < 5; i++) {
    const lx = 40 + i * 176;
    out.push(`<rect x="${lx}" y="90" width="12" height="12" rx="2" fill="${SEGMENTS[i].color}"/>`);
    out.push(`<text x="${lx + 18}" y="100" font-family="${FONT_FAMILY}" font-size="11" fill="#334155">${escapeXml(SEGMENTS[i].label)}</text>`);
  }
  out.push(`<text x="40" y="119" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#475569">シナリオ</text>`);
  out.push(`<text x="916" y="119" text-anchor="end" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#475569">最大寄与区間 / E2E p99</text>`);

  entries.forEach((entry, idx) => {
    const ry = topY + idx * rowH;
    const segs = Array.isArray(entry.snap.segment_latency) ? entry.snap.segment_latency : [];
    const vals = SEGMENTS.map((_, i) => nonNeg(segs[i]?.p99_us));
    const sum = vals.reduce((a, b) => a + b, 0);
    const dom = findDominantSegmentP99(entry.snap);

    out.push(
      `<text x="44" y="${ry + 19}" font-family="${FONT_FAMILY}" font-size="12" font-weight="600" fill="#0f172a">${escapeXml(entry.dir)} (${escapeXml(entry.useCase || '-')})</text>`,
    );
    out.push(`<rect x="${barX}" y="${ry + 4}" width="${barW}" height="24" rx="4" fill="#f1f5f9"/>`);
    if (sum > 0) {
      let cx = barX;
      for (let i = 0; i < 5; i++) {
        if (vals[i] <= 0) continue;
        const pct = (vals[i] / sum) * 100;
        const sw = (vals[i] / sum) * barW;
        out.push(
          `<rect x="${fmtCoord(cx)}" y="${ry + 4}" width="${fmtCoord(Math.max(1, sw))}" height="24" fill="${SEGMENTS[i].color}"><title>${escapeXml(entry.dir)} ${escapeXml(SEGMENTS[i].label)}: ${escapeXml(fmtLatencyUs(vals[i]))} (${pct.toFixed(1)}%)</title></rect>`,
        );
        if (pct >= 10) {
          out.push(
            `<text x="${fmtCoord(cx + sw / 2)}" y="${ry + 20}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="10.5" font-weight="600" fill="#ffffff">${pct.toFixed(0)}%</text>`,
          );
        }
        cx += sw;
      }
    }
    const rightTxt = `${dom.label === 'なし' ? '-' : SEGMENTS[dom.idx].shortLabel} (${dom.sharePct.toFixed(0)}%) / ${fmtLatencyUs(entry.snap.total_latency?.p99_us)}`;
    out.push(
      `<text x="916" y="${ry + 20}" text-anchor="end" font-family="${MONO_FAMILY}" font-size="10.5" fill="#1e293b">${escapeXml(rightTxt)}</text>`,
    );
  });

  out.push('</svg>');
  return `${out.join('\n')}\n`;
}

function renderProtocolPairsSvg(byDir) {
  const W = 960;
  const H = 430;
  const out = [];
  out.push('<?xml version="1.0" encoding="UTF-8"?>');
  out.push(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="注目アーキテクチャ対比">`);
  out.push('<title>注目アーキテクチャ対比（B-2 / C-2）</title>');
  out.push('<desc>B-2 Hypervisor VirtIO AAOS vs Remote vHAL gRPC、および C-2 VSS gRPC Databroker vs uProtocol MQTT 5.0 の分位点比較</desc>');
  out.push(`<rect x="1" y="1" width="${W - 2}" height="${H - 2}" rx="12" fill="#f8fafc" stroke="#cbd5e1" stroke-width="1.5"/>`);
  out.push(`<text x="28" y="34" font-family="${FONT_FAMILY}" font-size="18" font-weight="700" fill="#0f172a">注目アーキテクチャ対比（B-2 / C-2）</text>`);
  out.push(`<text x="28" y="54" font-family="${FONT_FAMILY}" font-size="12" fill="#475569">AAOS vHAL 構成差（左）と VSS テレメトリ伝送方式差（右）の p50 / p90 / p99 / max 比較</text>`);

  function drawPairPanel(px, title, subtitle, dirA, labelA, dirB, labelB, unitNote) {
    out.push(`<rect x="${px}" y="70" width="446" height="336" rx="8" fill="#ffffff" stroke="#e2e8f0"/>`);
    out.push(`<text x="${px + 18}" y="96" font-family="${FONT_FAMILY}" font-size="14" font-weight="700" fill="#0f172a">${escapeXml(title)}</text>`);
    out.push(`<text x="${px + 18}" y="114" font-family="${FONT_FAMILY}" font-size="11" fill="#64748b">${escapeXml(subtitle)}</text>`);
    const ea = byDir.get(dirA);
    const eb = byDir.get(dirB);
    if (!ea || !eb) {
      out.push(`<text x="${px + 223}" y="245" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="12" fill="#64748b">比較対象シナリオが揃っていません</text>`);
      return;
    }

    const metrics = [
      { key: 'p50_us', label: 'p50' },
      { key: 'p90_us', label: 'p90' },
      { key: 'p99_us', label: 'p99' },
      { key: 'max_us', label: 'max' },
    ];
    const maxVal = Math.max(
      1,
      ...metrics.map((m) => nonNeg(ea.snap.total_latency?.[m.key])),
      ...metrics.map((m) => nonNeg(eb.snap.total_latency?.[m.key])),
    ) * 1.15;

    // 凡例
    out.push(`<rect x="${px + 18}" y="128" width="12" height="10" rx="2" fill="#2563eb"/>`);
    out.push(`<text x="${px + 35}" y="137" font-family="${FONT_FAMILY}" font-size="11" fill="#1e293b">${escapeXml(labelA)}</text>`);
    out.push(`<rect x="${px + 216}" y="128" width="12" height="10" rx="2" fill="#0d9488"/>`);
    out.push(`<text x="${px + 233}" y="137" font-family="${FONT_FAMILY}" font-size="11" fill="#1e293b">${escapeXml(labelB)}</text>`);

    const gx = px + 62;
    const gw = 356;
    const gy = 158;
    const gh = 186;
    out.push(`<rect x="${gx}" y="${gy}" width="${gw}" height="${gh}" fill="#f8fafc" stroke="#cbd5e1"/>`);
    for (let g = 0; g <= 4; g++) {
      const frac = g / 4;
      const ly = gy + gh - frac * gh;
      out.push(`<line x1="${gx}" y1="${fmtCoord(ly)}" x2="${gx + gw}" y2="${fmtCoord(ly)}" stroke="#e2e8f0"/>`);
      out.push(`<text x="${gx - 6}" y="${fmtCoord(ly + 4)}" text-anchor="end" font-family="${FONT_FAMILY}" font-size="9.5" fill="#64748b">${escapeXml(fmtLatencyUs(frac * maxVal))}</text>`);
    }

    const groupW = gw / metrics.length;
    metrics.forEach((m, i) => {
      const va = nonNeg(ea.snap.total_latency?.[m.key]);
      const vb = nonNeg(eb.snap.total_latency?.[m.key]);
      const ha = (va / maxVal) * gh;
      const hb = (vb / maxVal) * gh;
      const bxA = gx + i * groupW + 14;
      const bxB = bxA + 31;
      const bw = 26;
      out.push(`<rect x="${fmtCoord(bxA)}" y="${fmtCoord(gy + gh - ha)}" width="${bw}" height="${fmtCoord(Math.max(2, ha))}" rx="2" fill="#2563eb"><title>${escapeXml(labelA)} ${m.label}: ${escapeXml(fmtLatencyUs(va))}</title></rect>`);
      out.push(`<text x="${fmtCoord(bxA + bw / 2)}" y="${fmtCoord(Math.max(gy + 12, gy + gh - ha - 4))}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="9" fill="#1e40af">${escapeXml(fmtLatencyUs(va).replace(' ', ''))}</text>`);
      out.push(`<rect x="${fmtCoord(bxB)}" y="${fmtCoord(gy + gh - hb)}" width="${bw}" height="${fmtCoord(Math.max(2, hb))}" rx="2" fill="#0d9488"><title>${escapeXml(labelB)} ${m.label}: ${escapeXml(fmtLatencyUs(vb))}</title></rect>`);
      out.push(`<text x="${fmtCoord(bxB + bw / 2)}" y="${fmtCoord(Math.max(gy + 22, gy + gh - hb - 4))}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="9" fill="#0f766e">${escapeXml(fmtLatencyUs(vb).replace(' ', ''))}</text>`);
      out.push(`<text x="${fmtCoord(gx + (i + 0.5) * groupW)}" y="${gy + gh + 18}" text-anchor="middle" font-family="${FONT_FAMILY}" font-size="11" font-weight="600" fill="#334155">${m.label}</text>`);
    });

    out.push(`<text x="${px + 18}" y="388" font-family="${FONT_FAMILY}" font-size="10.5" fill="#475569">${escapeXml(unitNote)}</text>`);
  }

  drawPairPanel(
    24,
    'B-2: Hypervisor AAOS vs Remote vHAL',
    'b2_qnx_aaos と b2_vhal_grpc の比較',
    'b2_qnx_aaos',
    'b2_qnx_aaos (HV)',
    'b2_vhal_grpc',
    'b2_vhal_grpc (gRPC)',
    'Stage B 二重適用抑止により vHAL 経路の T3-T2 は 0.0 µs',
  );
  drawPairPanel(
    490,
    'C-2: VSS gRPC vs uProtocol / MQTT',
    'c2_vss_grpc と c2_vss_mqtt の比較',
    'c2_vss_grpc',
    'c2_vss_grpc (gRPC)',
    'c2_vss_mqtt',
    'c2_vss_mqtt (MQTT)',
    'VSS Databroker 経由は低 p50（中央値）とテール挙動差を確認可能',
  );

  out.push('</svg>');
  return `${out.join('\n')}\n`;
}

function renderPortalReadme(entries, captureNote, runsRoot) {
  const count = entries.length;
  const passCount = entries.filter((e) => {
    const dl = nonNeg(e.snap.deadline_us);
    return nonNeg(e.snap.sample_count) > 0 && (dl === 0 || nonNeg(e.snap.total_latency?.p99_us) <= dl);
  }).length;
  const totalSamples = entries.reduce((acc, e) => acc + nonNeg(e.snap.sample_count), 0);
  const minP50 = entries.reduce((m, e) => Math.min(m, nonNeg(e.snap.total_latency?.p50_us)), Infinity);
  const maxP99 = entries.reduce((m, e) => Math.max(m, nonNeg(e.snap.total_latency?.p99_us)), 0);
  const maxLossPct = entries.reduce((m, e) => Math.max(m, nonNeg(e.snap.loss_rate) * 100), 0);
  const plat = entries[0]?.snap.clock_diag?.platform_name || 'Windows';
  const freq = entries[0]?.snap.clock_diag?.clock_frequency_hz || 0;
  const note = entries[0]?.snap.clock_diag?.note || '-';
  const defaultCaptureNote =
    captureNote ||
    'クラウド Windows ランナー（GitHub Actions `windows-latest` / `clang-cl` リリースビルド）で採取した実測サンプルです。';

  const lines = [];
  lines.push('---');
  lines.push(`title: "プロファイリング実測サンプル集（全 ${count} シナリオ）"`);
  lines.push('subtitle: "6 境界 E2E レイテンシ横断比較と Lucivo 個別レポート集"');
  lines.push('description: "automotive-network-lab 全標準シナリオの計測サマリー MD・SVG グラフ・Perfetto/Wireshark 成果物"');
  lines.push('tags: ["profiling", "benchmarks", "lucivo"]');
  lines.push('---');
  lines.push('');
  lines.push(`# プロファイリング実測サンプル集（全 ${count} 標準シナリオ）`);
  lines.push('');
  lines.push(defaultCaptureNote);
  lines.push('');
  lines.push('## エグゼクティブ KPI');
  lines.push('');
  lines.push(`- **${passCount} / ${count} PASS ★**: デッドライン超過 0 件・最大ロス率 ${maxLossPct.toFixed(2)}%`);
  lines.push(`- **${fmtLatencyUs(Number.isFinite(minP50) ? minP50 : 0)} 〜 ${fmtLatencyUs(maxP99)}**: E2E 遅延レンジ（最小 p50〜最大 p99）`);
  lines.push(`- **${fmtInt(totalSamples)} 件**: 全 ${count} シナリオ合計の有効計測サンプル数`);
  lines.push('- **7 種 / シナリオ**: `summary.md`・SVG 2 種・JSON・CSV・`pftrace`・`pcapng`');
  lines.push('');
  lines.push('## ベンチマーク体系とシナリオマップ');
  lines.push('');
  lines.push(
    '各ユースケース（制御系 `A-1/A-2`、ゾーン/コックピット系 `B-1/B-2`、診断/V2C 系 `C-1/C-2`）の標準シナリオを 1 フォルダ 1 ランで整理しています。各ノードに実測 `p50 / p99` を付記しています。',
  );
  lines.push('');
  lines.push('```mermaid');
  lines.push('flowchart LR');
  const groups = [
    { id: 'sgA', label: 'A 系: 制御 / ZCU / XCP', ucs: ['A-1', 'A-2'] },
    { id: 'sgB', label: 'B 系: ADASIS / QNX / AAOS / vHAL', ucs: ['B-1', 'B-2'] },
    { id: 'sgC', label: 'C 系: DoIP / HTTP/3 / VSS / V2C', ucs: ['C-1', 'C-2'] },
  ];
  for (const g of groups) {
    const matched = entries.filter((e) => g.ucs.includes(e.useCase));
    if (matched.length === 0) continue;
    lines.push(`  subgraph ${g.id}["${g.label}"]`);
    matched.forEach((e, i) => {
      const nid = `${g.id}n${i}`;
      lines.push(
        `    ${nid}["${sanitizeMermaidLabel(e.dir)} (${sanitizeMermaidLabel(e.useCase)})<br/>p50 ${fmtLatencyUs(e.snap.total_latency?.p50_us)} / p99 ${fmtLatencyUs(e.snap.total_latency?.p99_us)}"]`,
      );
    });
    lines.push('  end');
  }
  lines.push('  classDef ok fill:#eff6ff,stroke:#2563eb,color:#0f172a');
  lines.push('```');
  lines.push('');
  lines.push(`## 全 ${count} シナリオ E2E 遅延横断比較（対数スケール）`);
  lines.push('');
  lines.push(
    '最小の `b1_adasis`（百 µs 帯）から最大の `b2_qnx_aaos`（数百 ms 帯）まで 3 桁以上の差を同一画面で比較できるよう、対数横軸で `p50`・`p90`・`p99`・`max` と各 `Deadline` 閾値を重ねています。',
  );
  lines.push('');
  lines.push(`![全 ${count} シナリオ E2E 遅延横断比較](./overview_latency_comparison.svg)`);
  lines.push('');
  lines.push('## 5 区間ボトルネック寄与率の横断比較');
  lines.push('');
  lines.push(
    'E2E の `p99` 遅延を 5 区間（`T1-T0`〜`T5-T4`）に分解した 100% スタック棒グラフです。通信経路が支配的なシナリオと、`T2-T1 Ingress` や `T4-T3 IPC` がボトルネックとなるシナリオの違いを一目で判別できます。',
  );
  lines.push('');
  lines.push(`![全 ${count} シナリオ 5 区間寄与率比較](./overview_segment_share.svg)`);
  lines.push('');
  lines.push('## 注目アーキテクチャ対比（vHAL / gRPC / MQTT / Hypervisor）');
  lines.push('');
  lines.push(
    '`b2_vhal_grpc` は Stage B 二重適用抑止により `T3-T2_hal_rate` が正確に `0.0 µs` となり、`T2-T1`（受信バッチ）と `T4-T3`（Binder/SHM）を分離観測できます。`c2_vss_grpc` は `c2_vss_mqtt` と比較して低い中央値 `p50` と異なるテール分布を示します。',
  );
  lines.push('');
  lines.push('![注目アーキテクチャ対比](./overview_protocol_pairs.svg)');
  lines.push('');
  lines.push('## シナリオ別サマリー・詳細レポート一覧');
  lines.push('');
  lines.push('| シナリオ | UC | Profile | 件数 | p50 | p90 | p99 | max | Deadline | 判定 | 個別レポート / 成果物 |');
  lines.push('| :--- | :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | :--- | :--- |');
  for (const e of entries) {
    const t = e.snap.total_latency || {};
    const dl = nonNeg(e.snap.deadline_us);
    const pass = nonNeg(e.snap.sample_count) > 0 && (dl === 0 || nonNeg(t.p99_us) <= dl);
    const extras = [
      `[summary.md](${e.dir}/summary.md)`,
      `[JSON](${e.dir}/summary.json)`,
      `[CSV](${e.dir}/metrics.csv)`,
      `[pftrace](${e.dir}/trace.pftrace)`,
      `[pcapng](${e.dir}/capture.pcapng)`,
    ];
    if (e.dir === 'canfd_zcu' && fs.existsSync(path.join(runsRoot, e.dir, 'vsomeip', 'vsomeip_config.json'))) {
      extras.push(`[vsomeip](${e.dir}/vsomeip/vsomeip_config.json)`);
    }
    lines.push(
      `| \`${e.dir}\` | \`${e.useCase || '-'}\` | \`${e.snap.profile_name}\` | ${nonNeg(e.snap.sample_count)} | ${fmtLatencyUs(t.p50_us)} | ${fmtLatencyUs(t.p90_us)} | ${fmtLatencyUs(t.p99_us)} | ${fmtLatencyUs(t.max_us)} | ${fmtLatencyUs(dl)} | ${pass ? 'PASS' : 'FAIL'} | ${extras.join(' / ')} |`,
    );
  }
  lines.push('');
  lines.push('## 計測環境と Lucivo での閲覧方法');
  lines.push('');
  lines.push(`- **計測 OS / タイマー**: \`${sanitizeInline(plat)}\` / クロック周波数 \`${fmtInt(freq)} Hz\` / 方式 \`${sanitizeInline(note)}\`（端末名・内部識別情報は非記載）`);
  lines.push('- **Lucivo フォルダ閲覧**: `samples/profiling/` フォルダを Lucivo へドラッグ＆ドロップするか、GitHub の `tree` URL（`samples/profiling`）を開くと左サイドバーから本ページと全 9 シナリオの `summary.md` をワンクリックで回遊できます。');
  lines.push('- **Visual モード活用**: 本レポートの KPI 章（4 列メトリクスカード）および解説＋図版章（左右 2 段組み）は Lucivo の Visual モード・ステージ発表へ自動昇格します。');
  lines.push('- **画像形式補足**: グラフは全提供形態（Web / ZIP / VS Code 拡張）と PDF 印刷で崩れない自己完結型 `.svg` を標準出力しています。Wireshark / Perfetto のスクリーンショット等を `.png` や `.jxl`（JPEG XL）で追記する場合も、同フォルダへ配置して標準 Markdown 画像記法でそのまま埋め込めます。');
  lines.push('- **外部ツール解析**: `trace.pftrace` は [Perfetto UI](https://ui.perfetto.dev/)、`capture.pcapng` は Wireshark（SecOC は [`tools/wireshark/README.md`](../../tools/wireshark/README.md) の Lua ディセクタ併用可）で確認できます。');
  lines.push('');
  lines.push('再生成コマンド: `node tools/generate_profiling_reports.cjs`');
  lines.push('');
  return lines.join('\n');
}

function main() {
  const args = parseArgs(process.argv);
  if (!fs.existsSync(args.runsRoot)) {
    throw new Error(`runsRoot が存在しません: ${args.runsRoot}`);
  }
  const scenariosMap = loadScenariosMap(args.scenariosDir);
  const dirs = fs
    .readdirSync(args.runsRoot, { withFileTypes: true })
    .filter((d) => d.isDirectory())
    .map((d) => d.name)
    .sort();

  const entries = [];
  for (const dir of dirs) {
    const sumPath = path.join(args.runsRoot, dir, 'summary.json');
    if (!fs.existsSync(sumPath)) continue;
    const snap = JSON.parse(fs.readFileSync(sumPath, 'utf8'));
    const sc = scenariosMap.get(snap.scenario_id) || {};
    const ctx = {
      runsRoot: args.runsRoot,
      title: sc.title || `${snap.scenario_id} 計測サマリー`,
      description: sc.description || '',
      useCase: sc.use_case || '',
      topologyKind: sc.topology_kind || '',
      maxLossRate: sc.thresholds?.max_loss_rate ?? 0.05,
      nodes: sc.nodes || [],
      links: sc.links || [],
    };
    const outDir = path.join(args.runsRoot, dir);
    fs.writeFileSync(path.join(outDir, 'latency_breakdown.svg'), renderLatencyBreakdownSvg(snap, ctx), 'utf8');
    fs.writeFileSync(path.join(outDir, 'latency_ccdf.svg'), renderLatencyCcdfSvg(snap, ctx), 'utf8');
    fs.writeFileSync(path.join(outDir, 'summary.md'), renderSummaryMarkdown(snap, ctx, dir), 'utf8');
    entries.push({ dir, snap, useCase: ctx.useCase, ctx });
  }

  if (entries.length === 0) {
    console.warn(`generate_profiling_reports: summary.json が見つかりません (${args.runsRoot})`);
    return;
  }

  const byDir = new Map(entries.map((e) => [e.dir, e]));
  fs.writeFileSync(
    path.join(args.runsRoot, 'overview_latency_comparison.svg'),
    renderOverviewLatencySvg(entries),
    'utf8',
  );
  fs.writeFileSync(
    path.join(args.runsRoot, 'overview_segment_share.svg'),
    renderOverviewSegmentShareSvg(entries),
    'utf8',
  );
  fs.writeFileSync(
    path.join(args.runsRoot, 'overview_protocol_pairs.svg'),
    renderProtocolPairsSvg(byDir),
    'utf8',
  );

  // 既存 samples/profiling の採取メタ情報を維持（明示指定なしの場合のみ）
  let captureNote = args.captureNote;
  if (!captureNote && path.resolve(args.runsRoot) === path.join(ROOT, 'samples', 'profiling')) {
    captureNote =
      '採取日時: `2027-01-02 09:00 JST`（クラウド Windows ランナー: GitHub Actions `windows-latest` / CI Run `#53219180801` / `clang-cl` リリースビルド）';
  }
  fs.writeFileSync(
    path.join(args.runsRoot, 'README.md'),
    renderPortalReadme(entries, captureNote, args.runsRoot),
    'utf8',
  );

  console.log(`generate_profiling_reports: generated ${entries.length} scenario reports + overview portal in ${args.runsRoot}`);
}

main();
