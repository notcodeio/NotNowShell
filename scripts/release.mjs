import {execFileSync} from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'
import {pathToFileURL} from 'node:url'
import {buildPlugin, headPlugin, versionPlugin} from './semantic-release-build.mjs'

const baselineTag = 'v0.0.1'
const baselineCommit = 'aaf6ae815baa160c6a1dae81f5b34308feafd527' // v0.0.1 after contributor mailmap
const publish = process.env.GITHUB_ACTIONS === 'true' && !process.argv.includes('--dry-run')
// Public repo: only v0.0.1 on GitHub until this guard is removed and release notes are updated.
if (publish) {
    console.log('semantic-release publish skipped (OSS single release v0.0.1).')
    process.exit(0)
}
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
]
const packages = [
    'semantic-release@24.2.9',
    '@semantic-release/commit-analyzer@13.0.1',
    '@semantic-release/release-notes-generator@14.0.3',
    '@semantic-release/changelog@6.0.3',
    '@semantic-release/git@10.0.1',
    '@semantic-release/github@11.0.6',
    'conventional-changelog-conventionalcommits@8.0.0',
]
const steps = ['verifyConditions', 'analyzeCommits', 'verifyRelease', 'generateNotes', 'prepare', 'publish', 'success', 'fail', 'addChannel']

function git(args) {
    return execFileSync('git', args, {encoding: 'utf8'}).trim()
}

function ensureGitIdentity() {
    for (const [key, value] of [['user.name', 'github-actions[bot]'], ['user.email', '41898282+github-actions[bot]@users.noreply.github.com']]) {
        try {
            git(['config', key])
        } catch {
            git(['config', key, value])
        }
    }
}

function ensureBaseline() {
    try {
        execFileSync('git', ['rev-parse', '--verify', '--quiet', `refs/tags/${baselineTag}`], {stdio: 'ignore'})
    } catch {
        git(['tag', baselineTag, baselineCommit])
        if (publish) git(['push', 'origin', baselineTag])
    }
}

function ensureTools() {
    const tools = process.env.RELEASE_TOOLS
    if (!tools) throw new Error('Не задан RELEASE_TOOLS')
    fs.mkdirSync(tools, {recursive: true})
    fs.writeFileSync(path.join(tools, 'package.json'), JSON.stringify({
        private: true,
        overrides: {'@octokit/graphql': '9.0.5'},
    }))
    const args = ['install', '--prefix', tools, '--no-audit', '--no-fund', ...packages]
    const npmCli = path.join(path.dirname(process.execPath), 'node_modules', 'npm', 'bin', 'npm-cli.js')
    if (fs.existsSync(npmCli)) {
        execFileSync(process.execPath, [npmCli, ...args], {stdio: 'inherit'})
    } else {
        execFileSync('npm', args, {stdio: 'inherit', shell: true})
    }
    return tools
}

async function loadPlugin(tools, name) {
    const mod = await import(pathToFileURL(path.join(tools, 'node_modules', name, 'index.js')).href)
    const source = mod.default && typeof mod.default === 'object' ? mod.default : mod
    const plugin = {}
    for (const step of steps) if (typeof source[step] === 'function') plugin[step] = source[step]
    return plugin
}

const branch = git(['branch', '--show-current'])
if (branch !== 'main') {
    if (!publish) {
        console.log(`dry-run пропущен: ветка ${branch || 'detached'}`)
        process.exit(0)
    }
    git(['checkout', '-B', 'main'])
}
ensureBaseline()
if (publish) ensureGitIdentity()
const tools = ensureTools()
const semanticRelease = (await import(pathToFileURL(path.join(tools, 'node_modules', 'semantic-release', 'index.js')).href)).default
const analyzer = await loadPlugin(tools, '@semantic-release/commit-analyzer')
const notes = await loadPlugin(tools, '@semantic-release/release-notes-generator')
const analyzerConfig = {
    preset: 'conventionalcommits',
    releaseRules: [
        {type: 'feat', release: 'minor'},
        {type: 'fix', release: 'patch'},
        {type: 'perf', release: 'patch'},
    ],
}
const notesConfig = {preset: 'conventionalcommits', presetConfig: {types}}
const plugins = [
    [analyzer, analyzerConfig],
    [notes, notesConfig],
]
if (publish) {
    const changelog = await loadPlugin(tools, '@semantic-release/changelog')
    const gitPlugin = await loadPlugin(tools, '@semantic-release/git')
    const github = await loadPlugin(tools, '@semantic-release/github')
    plugins.push(
        [changelog, {changelogFile: 'CHANGELOG.md', changelogTitle: '# Список изменений'}],
        versionPlugin,
        buildPlugin,
        [gitPlugin, {
            assets: ['src/version.hpp', 'CHANGELOG.md'],
            message: 'chore: выпуск <%= nextRelease.version %> [skip ci]',
        }],
        headPlugin,
        [github, {
            assets: [
                {path: 'dist/NotNow-Setup-x64-*.exe', label: 'Установщик Windows'},
                {path: 'dist/NotNow-portable-x64.zip', label: 'Portable ZIP'},
            ],
            successCommentCondition: false,
            failCommentCondition: false,
        }],
    )
}

const result = await semanticRelease(
    {
        dryRun: !publish,
        ...(publish ? {} : {ci: false}),
        branches: ['main'],
        repositoryUrl: 'https://github.com/notcodeio/NotNowShell.git',
        tagFormat: 'v${version}',
        plugins,
    },
    {cwd: process.cwd(), env: process.env},
)

if (!result?.nextRelease) {
    console.log('Нет коммитов для выпуска')
    process.exit(0)
}
console.log(result.nextRelease.version)
