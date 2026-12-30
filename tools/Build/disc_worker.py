"""Package only decoder code, symbol dictionaries and the freshly built Win32 helpers."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / 'build'
MAP = ROOT.parent / 'mta_map_tools'
CODECS = ROOT.parent / 'MTA-VCS/tools'
BUILD_INPUTS = [MAP / 'references/librwgta/tools/storiesview/vcs_links.inc',
                ROOT.parent / 'g3DTZ/source/names/vcsnames.inc']


sys.path.insert(0, str(ROOT))
from tools.Installer import model_names


def package(output):
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        arguments = [sys.executable, '-B', '-m', 'PyInstaller', '--onefile', '--noupx', '--log-level', 'WARN',
                     '--specpath', folder, '--distpath', folder, '--workpath', folder,
                     '--name', 'StoriesInstaller', '--paths', str(ROOT), '--paths', str(MAP),
                     '--paths', str(CODECS)]
        for path in [*BUILD_INPUTS, model_names.export(Path(folder))]:
            arguments.extend(['--add-data', f'{path}{os.pathsep}.'])
        for name in ('StoriesModel.exe', 'StoriesModelLCS.exe', 'scm.exe'):
            arguments.extend(['--add-binary', str(BUILD / name) + os.pathsep + '.'])
        for module in ('import_vcs_traffic', 'build_vcs_model_converter', 'import_vcs_frontend',
                       'import_cutscene', 'matplotlib', 'tkinter', 'IPython', 'pandas', 'pytest'):
            arguments.extend(['--exclude-module', module])
        subprocess.run([*arguments, str(ROOT / 'tools/Installer/install_disc.py')], check=True)
        (Path(folder) / 'StoriesInstaller.exe').replace(output)
    deps = [*BUILD_INPUTS, *model_names.INPUTS, *MAP.glob('*.py'), *CODECS.glob('*.py')]
    for group in ('Installer', 'Assets', 'Build'):
        deps.extend((ROOT / 'tools' / group).glob('*.py'))
    Path(str(output) + '.d').write_text(f'{output.as_posix()}: ' + ' '.join(
        Path(os.path.relpath(p)).as_posix().replace(' ', '\\ ') for p in deps) + '\n', encoding='utf8')


if __name__ == '__main__':
    package(Path(sys.argv[1]))
