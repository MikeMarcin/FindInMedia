"""Exercise local Whisper through the real CLI with a deterministic effect double."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile


def main():
    binary = Path(sys.argv[1]).resolve()
    ffmpeg = shutil.which('ffmpeg')
    if ffmpeg is None:
        return 77
    with tempfile.TemporaryDirectory(prefix='fim-local-asr-') as directory:
        root = Path(directory)
        model = root / 'synthetic-model.bin'
        model.write_bytes(b'fixture model')
        media = root / 'silent.wav'
        subprocess.run([ffmpeg, '-v', 'error', '-f', 'lavfi',
                        '-i', 'anullsrc=r=16000:cl=mono', '-t', '1', str(media)], check=True)
        whisper = root / 'whisper-cli'
        whisper.write_text(
            '#!' + sys.executable + '\n'
            'import pathlib, sys, wave\n'
            'args = sys.argv[1:]\n'
            'with wave.open(args[args.index("-f") + 1], "rb") as audio:\n'
            '    assert (audio.getframerate(), audio.getnchannels()) == (16000, 1)\n'
            'out = pathlib.Path(args[args.index("-of") + 1] + ".vtt")\n'
            'out.write_text("WEBVTT\\n\\n00:00:00.000 --> 00:00:00.900\\nSynthetic chess transcript\\n")\n'
        )
        whisper.chmod(0o700)
        library = root / 'library'
        env = os.environ.copy()
        env['PATH'] = str(root) + os.pathsep + env.get('PATH', '')
        env.pop('FIM_ASR_MODEL', None)
        args = [str(binary), '--data-dir', str(library)]
        missing = subprocess.run(args + ['transcribe', str(media), '--json'], env=env,
                                 capture_output=True, text=True)
        assert missing.returncode and 'FIM_ASR_MODEL' in missing.stderr, missing
        env['FIM_ASR_MODEL'] = str(model)
        report = json.loads(subprocess.check_output(args + ['transcribe', str(media), '--json'], env=env))
        assert report['source_kind'] == 'local_asr' and report['engine'] == 'whisper.cpp'
        assert report['model_sha256'] == hashlib.sha256(model.read_bytes()).hexdigest()
        output = subprocess.check_output(args + ['search', 'synthetic chess', '--phrase'], env=env, text=True)
        assert 'Synthetic chess transcript' in output, output
        with sqlite3.connect(library / 'library.sqlite3') as db:
            assert db.execute('select source_kind,engine from caption_provenance').fetchall() == [
                ('local_asr', 'whisper.cpp')]
            assert db.execute('pragma user_version').fetchone() == (1,)
    return 0


if __name__ == '__main__':
    sys.exit(main())
