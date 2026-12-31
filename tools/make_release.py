"""Prepares a release: the clean public repository, the player package (zip + sha256) and the
debug symbols - all in release/ next to this project. Nothing is pushed or uploaded.

    python tools/make_release.py            (from the project folder, VS 2022 Build Tools installed)

Steps:
 1. Copies the public files (whitelist below) into release/repo and commits them there as
    LetsPlaymaker (first time: a new repository, branch main, one commit; later: a new commit on
    top). The commit hash goes into the program's version ("1.0.0 (abc1234)").
 2. Builds release/repo in release/build (RelWithDebInfo, third_party linked from this project).
 3. Installs the package to release/pkg, zips it, writes the SHA-256 and keeps the .pdb files in
    release/symbols-<version> (for crash dumps; not published).
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REL = ROOT / 'release'
REPO = REL / 'repo'
BUILD = REL / 'build'
PKG = REL / 'pkg'
AUTHOR = 'LetsPlaymaker'
EMAIL = '356192181+LetsPlaymaker@users.noreply.github.com'
VCVARS = r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'

FILES = ['.gitignore', 'CMakeLists.txt', 'build.cmd', 'README.md', 'LICENSE', 'NOTICE.md',
         'THIRD-PARTY-NOTICES.md', 'CHANGELOG.md', 'docs/GUIDE.md', 'docs/PLAYER.md', 'docs/PLAN.md',
         'docs/disks-readme.txt']
DIRS = ['config', 'src', 'tools']
# Tactics stays private until the user releases it: never exported, whatever the build flag.
SKIP = re.compile(r'(__pycache__|\.pyc$|^src[\\/]tactics([\\/]|$))')


def version():
    m = re.search(r'project\(speedball2_recomp VERSION (\d+)\.(\d+)\.(\d+)', (ROOT / 'CMakeLists.txt').read_text())
    major, minor, patch = m.groups()
    return f'{major}.{minor}.{patch}', (f'{major}.{minor}' if patch == '0' else f'{major}.{minor}.{patch}')


def git(*args, capture=False):
    env = dict(os.environ, GIT_AUTHOR_NAME=AUTHOR, GIT_AUTHOR_EMAIL=EMAIL, GIT_COMMITTER_NAME=AUTHOR,
               GIT_COMMITTER_EMAIL=EMAIL)
    r = subprocess.run(['git', '-C', str(REPO), *args], env=env, check=True, text=True,
                       capture_output=capture)
    return r.stdout.strip() if capture else None


def export():
    first = not (REPO / '.git').exists()
    if first:
        REPO.mkdir(parents=True, exist_ok=True)
        git('init', '-b', 'main')
    else:  # remove everything but .git and the third_party link, then copy afresh
        for e in REPO.iterdir():
            if e.name in ('.git', 'third_party'):
                continue
            shutil.rmtree(e) if e.is_dir() else e.unlink()
    for f in FILES:
        dst = REPO / f
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / f, dst)
    for d in DIRS:
        for src in (ROOT / d).rglob('*'):
            rel = src.relative_to(ROOT)
            if src.is_dir() or SKIP.search(str(rel)):
                continue
            dst = REPO / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)
    git('config', 'core.autocrlf', 'false')
    git('add', '-A')
    if git('status', '--porcelain', capture=True):
        full, short = version()
        msg = f'Speedball 2 - Brutally Enhanced {short}'
        git('commit', '-q', '-m', msg + '\n\nCo-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>')
    return git('rev-parse', '--short=7', 'HEAD', capture=True)


def link_third_party():
    tp = REPO / 'third_party'
    if not tp.exists():
        subprocess.run(['cmd', '/c', 'mklink', '/J', str(tp), str(ROOT / 'third_party')], check=True,
                       capture_output=True)


def build():
    if BUILD.exists():
        shutil.rmtree(BUILD)
    if PKG.exists():
        shutil.rmtree(PKG)
    script = REL / 'build_release.cmd'
    lines = ['@echo off',
             f'call "{VCVARS}" >nul || exit /b 1',
             f'cmake -S "{REPO}" -B "{BUILD}" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo || exit /b 1',
             f'cmake --build "{BUILD}" || exit /b 1',
             f'cmake --install "{BUILD}" --prefix "{PKG}" || exit /b 1']
    script.write_text('\r\n'.join(lines) + '\r\n', encoding='ascii')
    subprocess.run(['cmd', '/c', str(script)], check=True)


def package(short, commit):
    name = f'Speedball2-Brutally-Enhanced-v{short}-windows-x64'
    zpath = REL / f'{name}.zip'
    if zpath.exists():
        zpath.unlink()
    with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted(PKG.rglob('*')):
            if f.is_file():
                z.write(f, f'{name}/{f.relative_to(PKG).as_posix()}')
    h = hashlib.sha256(zpath.read_bytes()).hexdigest()
    (REL / f'{name}.zip.sha256').write_text(f'{h}  {name}.zip\n', encoding='ascii', newline='\n')
    sym = REL / f'symbols-v{short}-{commit}'
    sym.mkdir(exist_ok=True)
    for p in BUILD.glob('*.pdb'):
        shutil.copy2(p, sym / p.name)
    for e in ('speedball2.exe', 'sb2build.exe'):
        shutil.copy2(BUILD / e, sym / e)
    return zpath, h


def main():
    full, short = version()
    commit = export()
    print(f'repo: {REPO} at {commit}')
    link_third_party()
    build()
    zpath, h = package(short, commit)
    print(f'package: {zpath} ({zpath.stat().st_size / 1e6:.1f} MB)')
    print(f'sha256: {h}')
    print(f'version: {full} ({commit})')


if __name__ == '__main__':
    sys.exit(main())
