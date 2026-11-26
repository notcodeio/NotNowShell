import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const baselineTag = 'v1.0.0';
const baselineCommit = 'b6dad29364545dbf453f52d06ebe7a5bb4f858e2';
const publish = process.env.GITHUB_ACTIONS === 'true' && !process.argv.includes('--dry-run');
const types = [
    {type: 'feat', section: 'Новое'},
    {type: 'fix', section: 'Исправления'},
    {type: 'perf', section: 'Скорость'},
    {type: 'chore', hidden: true},
    {type: 'docs', hidden: true},
    {type: 'style', hidden: true},
    {type: 'refactor', hidden: true},
    {type: 'test', hidden: true},
    {type: 'ci', hidden: true},
    {type: 'build', hidden: true},
];

function git(args, options = {}) {
    return execFileSync('git', args, {encoding: 'utf8', ...options}).trim();
}

function output(name, value) {
    if (!process.env.GITHUB_OUTPUT) return;
    fs.appendFileSync(process.env.GITHUB_OUTPUT, `${name}=${value}\n`);
}

function ensureBaseline() {
    try {
        execFileSync('git', ['rev-parse', '--verify', '--quiet', `refs/tags/${baselineTag}`], {stdio: 'ignore'});
    } catch {
        git(['tag', baselineTag, baselineCommit]);
        if (publish) git(['push', 'origin', baselineTag]);
    }
}

function writeVersion(version) {
    const file = 'src/version.hpp';
    const text = fs.readFileSync(file, 'utf8');
    const next = text.replace(
        /(L")\d+\.\d+\.\d+(";\s*\/\/ x-release-please-version)/,
        `$1${version}$2`,
    );
    if (next === text) throw new Error('В src/version.hpp не найдена строка версии');
    fs.writeFileSync(file, next);
}

function writeChangelog(notes) {
    const file = 'CHANGELOG.md';
    const body = notes.trim();
    const heading = body.split('\n')[0];
    const title = '# Список изменений\n\n';
    const existing = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '';
    if (heading && existing.includes(heading)) return;
    const previous = existing.replace(/^# Список изменений\n+/, '');
    fs.writeFileSync(file, `${title}${body}\n\n${previous}`.trimEnd() + '\n');
}

function ensureTools() {
    const tools = process.env.RELEASE_TOOLS;
    if (!tools) throw new Error('Не задан RELEASE_TOOLS');
    fs.mkdirSync(tools, {recursive: true});
    if (!fs.existsSync(path.join(tools, 'node_modules/semantic-release/package.json'))) {
        fs.writeFileSync(path.join(tools, 'package.json'), JSON.stringify({
            private: true,
            overrides: {'@octokit/graphql': '9.0.5'},
        }));
        execFileSync('npm', [
            'install', '--prefix', tools, '--no-audit', '--no-fund',
            'semantic-release@24.2.7',
            '@semantic-release/commit-analyzer@13.0.1',
            '@semantic-release/release-notes-generator@14.0.3',
            'conventional-changelog-conventionalcommits@8.0.0',
        ], {stdio: 'inherit'});
    }
    return tools;
}

const branch = git(['branch', '--show-current']);
if (branch !== 'main') {
    if (!publish) {
        output('published', 'false');
        console.log(`dry-run пропущен: ветка ${branch || 'detached'}`);
        process.exit(0);
    }
    git(['checkout', '-B', 'main']);
}
ensureBaseline();
if (publish && publishExistingWithoutInstaller()) process.exit(0);
const tools = ensureTools();
const semanticRelease = (await import(pathToFileURL(path.join(tools, 'node_modules/semantic-release/index.js')))).default;
const result = await semanticRelease(
    {
        dryRun: true,
        ci: false,
        branches: ['main'],
        repositoryUrl: 'https://github.com/notcodemikenovum/NotNowShell.git',
        tagFormat: 'v${version}',
        plugins: [
            [
                '@semantic-release/commit-analyzer',
                {
                    preset: 'conventionalcommits',
                    releaseRules: [
                        {type: 'feat', release: 'minor'},
                        {type: 'fix', release: 'patch'},
                        {type: 'perf', release: 'patch'},
                    ],
                },
            ],
            [
                '@semantic-release/release-notes-generator',
                {preset: 'conventionalcommits', presetConfig: {types}},
            ],
        ],
    },
    {cwd: process.cwd(), env: process.env},
);

function releaseHasInstaller(tag) {
    const raw = execFileSync('gh', ['release', 'view', tag, '--json', 'assets'], {encoding: 'utf8'});
    const assets = JSON.parse(raw).assets || [];
    return assets.some((asset) => String(asset.name).toLowerCase().endsWith('.exe'));
}

function publishExistingWithoutInstaller() {
    let tag = '';
    try {
        tag = git(['describe', '--tags', '--abbrev=0', '--match', 'v[0-9]*']);
    } catch {
        return false;
    }
    if (!/^\d+\.\d+\.\d+$/.test(tag.slice(1))) return false;
    let hasInstaller = false;
    try {
        hasInstaller = releaseHasInstaller(tag);
    } catch {
        return false;
    }
    if (hasInstaller) return false;
    output('published', 'true');
    output('version', tag.slice(1));
    output('tag', tag);
    output('sha', git(['rev-parse', `${tag}^{}`]));
    output('notes', 'false');
    console.log(`У ${tag} нет установщика`);
    return true;
}

if (!result?.nextRelease) {
    output('published', 'false');
    console.log('Нет коммитов для выпуска');
    process.exit(0);
}

const version = result.nextRelease.version;
if (!/^\d+\.\d+\.\d+$/.test(version)) throw new Error(`Непонятная версия: ${version}`);
const notes = `${result.nextRelease.notes.trim()}\n`;
console.log(notes);

if (!publish) {
    output('published', 'false');
    console.log(`dry-run ${version}`);
    process.exit(0);
}

writeVersion(version);
writeChangelog(notes);
const dirty = git(['status', '--porcelain', '--', 'src/version.hpp', 'CHANGELOG.md']);
if (dirty) {
    const author = ['-c', 'user.name=github-actions[bot]', '-c', 'user.email=41898282+github-actions[bot]@users.noreply.github.com'];
    git([...author, 'add', '--', 'src/version.hpp', 'CHANGELOG.md']);
    git([...author, 'commit', '-m', `chore: выпуск ${version} [skip ci]`]);
    git(['push', 'origin', 'HEAD:main']);
}
const sha = git(['rev-parse', 'HEAD']);
const tag = `v${version}`;
fs.writeFileSync('release-notes.md', notes);
output('published', 'true');
output('version', version);
output('tag', tag);
output('sha', sha);
output('notes', 'true');
