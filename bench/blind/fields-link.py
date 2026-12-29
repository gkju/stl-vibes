"""Copies what mold is linked from to /study/inputs, and writes the linker's arguments there."""
import os, re, shlex, shutil, subprocess
command = subprocess.run('ninja -C /study/build -t commands mold | tail -1', shell=True, capture_output=True, text=True).stdout.strip()
link = next(part for part in command.split('&&') if ' -o mold ' in part)
said = subprocess.run(link + ' -###', shell=True, capture_output=True, text=True, cwd='/study/build').stderr
words = shlex.split(next(line for line in said.splitlines() if 'collect2' in line and ' -o ' in line))[1:]
kept, skip = [], False
for word in words:
    if skip:
        skip = False
    elif word == '-o' or word == '-plugin':
        skip = True
    elif word.startswith('-plugin'):
        pass
    elif os.path.isfile(os.path.join('/study/build', word)) and not word.startswith('/usr/lib'):
        name = re.sub(r'\W', '_', word) + os.path.splitext(word)[1]
        shutil.copy(os.path.join('/study/build', word), f'/study/inputs/{name}')
        kept.append(f'/study/inputs/{name}')
    else:
        kept.append(word)
open('/study/inputs/link', 'w').write('\n'.join(map(shlex.quote, kept)) + '\n')
