"""Build identity refreshes on commits, tags and uncommitted changes."""
import os
from pathlib import Path
import subprocess
import tempfile

SCRIPT = Path(__file__).resolve().parents[1] / 'cmake/version.cmake'


def run(*args, cwd):
    return subprocess.check_output(args, cwd=cwd, text=True,
                                   creationflags=subprocess.CREATE_NO_WINDOW).strip()


def main():
    with tempfile.TemporaryDirectory(dir=os.environ.get('DFM_TEST_WORK')) as folder:
        repo = Path(folder)
        run('git', 'init', '-q', cwd=repo)
        run('git', 'config', 'user.email', 'test@example.invalid', cwd=repo)
        run('git', 'config', 'user.name', 'Version test', cwd=repo)
        source = repo / 'source'
        source.write_text('one')
        run('git', 'add', 'source', cwd=repo)
        run('git', 'commit', '-qm', 'one', cwd=repo)
        header = repo / 'version.h'

        def version(release=''):
            run('cmake', f'-DSOURCE_DIR={repo}', f'-DOUTPUT={header}',
                f'-DRELEASE_VERSION={release}', '-P', str(SCRIPT), cwd=repo)
            return header.read_text().split('"')[1]

        short = run('git', 'rev-parse', '--short=7', 'HEAD', cwd=repo)
        assert version() == short
        run('git', 'tag', 'v1.2.3', cwd=repo)
        assert version() == 'v1.2.3'
        stamp = header.stat().st_mtime_ns
        assert version() == 'v1.2.3' and header.stat().st_mtime_ns == stamp
        source.write_text('two')
        assert version() == f'v1.2.3 +{short}*'
        run('git', 'commit', '-qam', 'two', cwd=repo)
        short2 = run('git', 'rev-parse', '--short=7', 'HEAD', cwd=repo)
        assert short2 != short and version() == f'v1.2.3 +{short2}'
        assert version('v1.2.4') == 'v1.2.4'  # workflow creates this tag after building
        assert version() == f'v1.2.3 +{short2}'
        # Published releases can live on a branch outside the local build's ancestry.
        run('git', 'checkout', '-q', '--orphan', 'published', cwd=repo)
        run('git', 'commit', '-qm', 'published', cwd=repo)
        for tag in ('v1.2.9', 'v1.2.11', 'v99.0.0-preview'):
            run('git', 'tag', tag, cwd=repo)
        run('git', 'checkout', '-q', '--detach', short2, cwd=repo)
        assert version() == f'v1.2.11 +{short2}'
        source.write_text('three')
        assert version() == f'v1.2.11 +{short2}*'
    print('PASS: untagged, release, dirty, new commit, unchanged header, workflow release and highest disconnected release')


if __name__ == '__main__':
    main()
