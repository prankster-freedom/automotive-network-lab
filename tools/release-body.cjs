#!/usr/bin/env node
'use strict';

/**
 * GitHub Release 本文生成ツール（正式版 / Canary 共通）。
 * 使い方:
 *   正式版: node tools/release-body.cjs <version> <tag> <owner/repo> <outFile>
 *   Canary: node tools/release-body.cjs <version> <tag> <owner/repo> <outFile> --canary <label> <sha>
 */
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const UNIT = 'automotive-network-lab';
const TARGET = 'windows-x64';
const EXT = 'zip';

function escapeRegExp(text) {
  return text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
}

function extractReleaseNoteSection(notesText, version) {
  const lines = notesText.replace(/\r\n/g, '\n').split('\n');
  const headingRe = new RegExp(`^##\\s+${escapeRegExp(version)}(?:[（(\\s]|$)`);
  const nextHeadingRe = /^##\s+/;

  let startIdx = -1;
  for (let i = 0; i < lines.length; i += 1) {
    if (headingRe.test(lines[i])) {
      startIdx = i;
      break;
    }
  }
  if (startIdx < 0) {
    throw new Error(`release-notes.md に見出し "## ${version}" が見つかりません。`);
  }

  let endIdx = lines.length;
  for (let i = startIdx + 1; i < lines.length; i += 1) {
    if (nextHeadingRe.test(lines[i])) {
      endIdx = i;
      break;
    }
  }

  while (endIdx > startIdx + 1 && lines[endIdx - 1].trim() === '') {
    endIdx -= 1;
  }

  const sectionLines = lines.slice(startIdx, endIdx);
  const hasBullet = sectionLines.slice(1).some((line) => /^\s*-\s+\S/.test(line));
  if (!hasBullet) {
    throw new Error(`release-notes.md の "## ${version}" 節に箇条書き本文がありません。`);
  }
  return sectionLines.join('\n');
}

function buildOfficialBody(version, tag, repo) {
  const notesPath = path.join(ROOT, 'release-notes.md');
  if (!fs.existsSync(notesPath)) {
    throw new Error(`release-notes.md が見つかりません: ${notesPath}`);
  }
  const section = extractReleaseNoteSection(fs.readFileSync(notesPath, 'utf8'), version);
  const fileName = `${UNIT}-${TARGET}-${version}.${EXT}`;
  const releaseUrl = `https://github.com/${repo}/releases/tag/${tag}`;

  return [
    `Download \`${fileName}\` from **Assets** below (prebuilt Windows x64 binaries, UI bundle, scenarios, and protocol references).`,
    'Do not use the auto-generated `Source code (zip)` / `Source code (tar.gz)` archives if you want ready-to-run binaries.',
    '',
    '---',
    '',
    `配布ファイルは下の **Assets** から \`${fileName}\` をダウンロードしてください（ビルド済み Windows x64 実行ファイル・UI・シナリオ・プロトコルリファレンス同梱）。`,
    'GitHub が自動生成する `Source code (zip)` / `Source code (tar.gz)` にはビルド済み実行ファイルは含まれません。',
    '',
    `リリースページ: ${releaseUrl}`,
    '',
    section,
    '',
  ].join('\n');
}

function buildCanaryBody(version, tag, repo, label, sha) {
  const fileName = `${UNIT}-canary-${TARGET}-${version}.${EXT}`;
  const releaseUrl = `https://github.com/${repo}/releases/tag/${tag}`;

  return [
    `Pre-release verification build (${label}) generated from commit \`${sha}\`.`,
    `Download \`${fileName}\` from **Assets** below. Do not use the auto-generated \`Source code\` archives if you want ready-to-run binaries.`,
    'Older Canary pre-releases are deleted automatically when a newer Canary is published. Use the latest official release for regular use.',
    '',
    '---',
    '',
    `コミット \`${sha}\` から作成した検証用プレリリース（\`${label}\`）です。`,
    `配布ファイルは下の **Assets** から \`${fileName}\` をダウンロードしてください（GitHub 自動生成の \`Source code\` アーカイブにはビルド済み実行ファイルは含まれません）。`,
    '新しい Canary が公開されると古いプレリリースは自動で削除されます。普段の利用には正式版をお使いください。',
    '',
    `リリースページ: ${releaseUrl}`,
    '',
  ].join('\n');
}

function main(argv) {
  if (argv.length < 4) {
    throw new Error(
      '使い方: node tools/release-body.cjs <version> <tag> <owner/repo> <outFile> [--canary <label> <sha>]',
    );
  }
  const [version, tag, repo, outFile, mode, label, sha] = argv;
  let body;
  if (mode === '--canary') {
    if (!label || !sha) {
      throw new Error('--canary 指定時は <label> と <sha> が必須です。');
    }
    body = buildCanaryBody(version, tag, repo, label, sha);
  } else if (mode === undefined) {
    body = buildOfficialBody(version, tag, repo);
  } else {
    throw new Error(`不明なオプションです: ${mode}`);
  }

  fs.mkdirSync(path.dirname(path.resolve(outFile)), { recursive: true });
  fs.writeFileSync(outFile, body, 'utf8');
}

if (require.main === module) {
  try {
    main(process.argv.slice(2));
  } catch (err) {
    console.error(err.message);
    process.exit(1);
  }
}

module.exports = {
  extractReleaseNoteSection,
  buildOfficialBody,
  buildCanaryBody,
};
