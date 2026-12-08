import {execFileSync} from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'

const versionLine = /(L")\d+\.\d+\.\d+(";\s*\/\/ x-release-please-version)/

export function writeVersion(cwd, version) {
    const file = path.join(cwd, 'src', 'version.hpp')
    const text = fs.readFileSync(file, 'utf8')
    if (!versionLine.test(text)) throw new Error('В src/version.hpp не найдена строка версии')
    const next = text.replace(versionLine, `$1${version}$2`)
    if (next !== text) fs.writeFileSync(file, next)
}

export function dropDuplicateRelease(text, version) {
    const escaped = version.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')
    const heading = new RegExp(`^## \\[${escaped}\\]`, 'gm')
    const found = []
    for (const match of text.matchAll(heading)) found.push(match.index)
    if (found.length < 2) return text
    const second = found[1]
    const rest = text.slice(second)
    const next = rest.slice(1).search(/\n## \[/)
    const tail = next < 0 ? '' : rest.slice(next + 2)
    return `${text.slice(0, second)}${tail}`.replace(/\n{3,}/g, '\n\n').trimEnd() + '\n'
}

function dedupeChangelog(cwd, version) {
    const file = path.join(cwd, 'CHANGELOG.md')
    if (!fs.existsSync(file)) return
    const text = fs.readFileSync(file, 'utf8')
    const next = dropDuplicateRelease(text, version)
    if (next !== text) fs.writeFileSync(file, next)
}

function runPowerShell(cwd, env, args) {
    execFileSync('powershell.exe', ['-NoProfile', '-ExecutionPolicy', 'Bypass', ...args], {
        cwd,
        env,
        stdio: 'inherit',
    })
}

export const versionPlugin = {
    async prepare(_pluginConfig, context) {
        const {cwd, nextRelease} = context
        writeVersion(cwd, nextRelease.version)
        dedupeChangelog(cwd, nextRelease.version)
    },
}

export const buildPlugin = {
    async prepare(_pluginConfig, context) {
        const {cwd, env, logger, nextRelease} = context
        if (process.platform !== 'win32') throw new Error('Сборка установщика запускается только на Windows')
        const version = nextRelease.version
        const output = `dist\\NotNow-Setup-x64-${version}.exe`
        runPowerShell(cwd, env, ['-File', 'setup-toolchain.ps1'])
        runPowerShell(cwd, env, ['-File', 'build.ps1'])
        runPowerShell(cwd, env, ['-File', 'package-setup.ps1', '-Output', output])
        runPowerShell(cwd, env, ['-File', 'package.ps1'])
        const exe = path.join(cwd, 'dist', `NotNow-Setup-x64-${version}.exe`)
        const portable = path.join(cwd, 'dist', 'NotNow-portable-x64.zip')
        if (!fs.existsSync(exe)) throw new Error(`Установщик не собран: ${output}`)
        if (!fs.existsSync(portable)) throw new Error('Portable ZIP не собран: dist\\NotNow-portable-x64.zip')
        const dist = path.join(cwd, 'dist')
        for (const name of fs.readdirSync(dist)) {
            if (/^NotNow-Setup-x64-.*\.exe$/i.test(name) && name !== path.basename(exe)) fs.unlinkSync(path.join(dist, name))
        }
        logger.log('Установщик %s, portable %s', exe, portable)
    },
}

export const headPlugin = {
    async prepare(_pluginConfig, context) {
        context.nextRelease.gitHead = execFileSync('git', ['rev-parse', 'HEAD'], {
            cwd: context.cwd,
            env: context.env,
            encoding: 'utf8',
        }).trim()
    },
}
