#!/usr/bin/env node
// One-command release pipeline for OpenVLSI Web + openvlsi-engine CDN:
//   node web/release.mjs --tag e2 [--engine-dir ~/eda/release/openvlsi-engine] [--deploy preview|prod]
// Stops immediately on any failed stamp, git push, jsDelivr checksum mismatch, or check-engine failure.
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const webDir = path.dirname(new URL(import.meta.url).pathname);
const repoRoot = path.join(webDir, '..');
const args = process.argv.slice(2);

let tag = '';
let engineDir = path.join(os.homedir(), 'eda', 'release', 'openvlsi-engine');
let deployMode = 'none';
let skipEnginePush = false;

for (let i = 0; i < args.length; i++) {
  if (args[i] === '--tag' && i + 1 < args.length) tag = args[++i];
  else if (args[i] === '--engine-dir' && i + 1 < args.length) engineDir = args[++i];
  else if (args[i] === '--deploy' && i + 1 < args.length) deployMode = args[++i];
  else if (args[i] === '--skip-engine-push') skipEnginePush = true;
}

if (!/^e\d+$/.test(tag)) {
  console.error('Usage: node web/release.mjs --tag e<N> [--engine-dir <path>] [--deploy none|preview|prod] [--skip-engine-push]');
  process.exit(1);
}

const run = (cmd, cmdArgs, cwd = repoRoot) => {
  console.log(`$ (${path.basename(cwd)}) ${cmd} ${cmdArgs.join(' ')}`);
  return execFileSync(cmd, cmdArgs, { cwd, stdio: 'inherit' });
};
const out = (cmd, cmdArgs, cwd = repoRoot) => execFileSync(cmd, cmdArgs, { cwd, encoding: 'utf8' }).trim();

const cdnUrl = `https://cdn.jsdelivr.net/gh/OpenVLSIcreator/openvlsi-engine@${tag}/`;
const ovSha = out('git', ['rev-parse', 'HEAD'], repoRoot);
const tsSha = out('git', ['rev-parse', 'HEAD'], path.join(repoRoot, 'acutesim_engine'));

// 1. Bundle Studio UI and stamp web/e/ + web/studio/engine.json
run('node', ['web/bundle-studio.mjs'], repoRoot);
run('node', ['web/stamp.mjs', '--cdn', cdnUrl], repoRoot);

// 2. Sync openvlsi-engine repo, tag immutably, and push
if (!skipEnginePush) {
  if (!fs.existsSync(path.join(engineDir, '.git'))) {
    console.error(`Engine repo not found at ${engineDir}`);
    process.exit(1);
  }
  const existingTags = out('git', ['tag', '-l', tag], engineDir);
  if (existingTags === tag) {
    console.error(`Tag ${tag} already exists in ${engineDir}. Tags are immutable; bump to the next eN tag.`);
    process.exit(1);
  }
  for (const ent of fs.readdirSync(engineDir)) {
    if (ent === '.git') continue;
    fs.rmSync(path.join(engineDir, ent), { recursive: true, force: true });
  }
  fs.cpSync(path.join(webDir, 'e'), engineDir, { recursive: true });
  for (const [src, dst] of [
    [path.join(repoRoot, 'LICENSE'), 'LICENSE'],
    [path.join(repoRoot, 'NOTICE'), 'NOTICE'],
    [path.join(webDir, 'studio', 'notices.txt'), 'NOTICES.txt'],
    [path.join(webDir, 'engine', 'models-notices.txt'), 'MODELS-NOTICES.txt'],
  ]) {
    if (fs.existsSync(src)) fs.copyFileSync(src, path.join(engineDir, dst));
  }
  fs.writeFileSync(path.join(engineDir, 'SOURCE.json'), JSON.stringify({
    tag, openvlsi_commit: ovSha, treespice_commit: tsSha,
  }, null, 2) + '\n');
  run('git', ['add', '-A'], engineDir);
  const status = out('git', ['status', '--porcelain'], engineDir);
  if (status) {
    run('git', ['commit', '-m', `${tag}: stamped WebAssembly engine and process packs (OpenVLSI ${ovSha.slice(0, 7)}, TreeSPICE ${tsSha.slice(0, 7)})`], engineDir);
  }
  run('git', ['tag', '-a', tag, '-m', `OpenVLSI engine assets ${tag}`], engineDir);
  run('git', ['push', 'origin', 'main', tag], engineDir);
}

// 3. Verify every single asset on jsDelivr matches its SHA-256 SRI and COEP headers (stops on any failure)
run('node', ['web/verify-cdn.mjs', cdnUrl], repoRoot);

// 4. Run full engine delivery checks locally
run('node', ['web/studio/check-engine.mjs'], repoRoot);

// 5. Optional Vercel deploy
if (deployMode === 'preview') {
  run('vercel', ['deploy', '--yes', '--scope', 'open-vlsi'], webDir);
} else if (deployMode === 'prod') {
  run('vercel', ['deploy', '--prod', '--yes', '--scope', 'open-vlsi'], webDir);
}

console.log(`Release pipeline complete for ${tag} (${cdnUrl}).`);
