"""Private SALF worker for the large PS2 streaming banks. The ASI owns publication."""
from contextlib import redirect_stderr, redirect_stdout
import os
from pathlib import Path
import sys
import tempfile
import traceback
from types import SimpleNamespace
from concurrent.futures import ThreadPoolExecutor

os.environ['OPENBLAS_NUM_THREADS'] = '1'
os.environ['OMP_NUM_THREADS'] = '1'


def install(host, image, work):
    from tools.Installer.models import convert_models
    from tools.Installer.world import convert_world
    from tools.Installer.scenes import convert_cast, convert_scenes
    from tools.Installer.layout import assemble_base, load_lists

    bundle = Path(sys._MEIPASS)
    source = work / 'input'
    ctx = SimpleNamespace(host=host, image=image, work=work, out=work / 'out', base=work / 'player',
                          objects=work / 'script_assets', city=work / 'city', data=source / 'data',
                          report=source / 'roster.tsv', raw=source / 'models.img', cuts=source / 'cuts.img',
                          labels=source / 'soldier.tsv', converter=bundle / 'StoriesModel.exe',
                          scanner=bundle / 'scm.exe', names=bundle / 'vcsnames.inc', links=bundle / 'vcs_links.inc')
    for folder in (ctx.base, ctx.out / 'data/maps', ctx.out / 'anim', ctx.out / 'text', ctx.out / 'models',
                   ctx.out / '.install/host'):
        folder.mkdir(parents=True)
    tempfile.tempdir = str(work)
    status = work / 'status'

    def report(text):
        print(text, flush=True)
        status.write_text(text, encoding='ascii')

    report('Binding PS2 models and animations')
    player, omitted = convert_models(ctx)
    report('Converting VCS islands and cutscene actors')
    with ThreadPoolExecutor(max_workers=1) as pool:
        pending = pool.submit(convert_cast, ctx, player)
        convert_world(ctx)
        view = pending.result()
    report('Retargeting original motion and face tracks')
    office = convert_scenes(ctx, view)
    report('Building PC load lists and archives')
    assemble_base(ctx, office)
    load_lists(ctx, omitted)
    report('Validating the converted game')


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] == '--stories-package':
        from tools.Installer.sa_package import generate
        root = Path(sys.argv[2]).resolve(strict=True)
        if Path.cwd().parent != root / '.install' or not Path.cwd().name.startswith('publish-'):
            raise ValueError('Expected package installation workspace')
        with Path('worker.log').open('w', encoding='utf8') as log, redirect_stdout(log), redirect_stderr(log):
            try:
                if sys.argv[3] not in ('VCS', 'LCS'):
                    raise ValueError('Invalid game')
                generate(root, sys.argv[3], Path.cwd())
            except Exception:
                traceback.print_exc(file=log)
                raise SystemExit(1)
        raise SystemExit(0)
    if len(sys.argv) == 4 and sys.argv[1] == '--lcs-assets':
        from tools.Installer.lcs_package import convert
        image, work = (Path(arg).resolve(strict=True) for arg in sys.argv[2:])
        if work != Path.cwd() or work.name != 'decoder' or work.parent.parent.name != '.install':
            raise ValueError('Expected the LCS installer workspace')
        with (work/'worker.log').open('w', encoding='utf8') as log, redirect_stdout(log), redirect_stderr(log):
            try:
                convert(image, work, Path(sys._MEIPASS)/'StoriesModelLCS.exe')
            except Exception:
                traceback.print_exc(file=log)
                raise SystemExit(1)
        raise SystemExit(0)
    game, disc, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:])
    if not scratch.name.startswith('disc-') or scratch.parent.parent.name != '.install':
        raise ValueError('Expected an isolated installation workspace')
    with (scratch / 'worker.log').open('x', encoding='utf8') as log:
        with redirect_stdout(log), redirect_stderr(log):
            try:
                install(game, disc, scratch)
            except Exception:
                traceback.print_exc(file=log)
                raise SystemExit(1)
