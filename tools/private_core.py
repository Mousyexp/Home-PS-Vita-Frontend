"""Give each static console core private symbols, including its own globals."""
from pathlib import Path
import subprocess as sp
import sys
prefix, source, output, tools = sys.argv[1:]
mapping = Path(output+'.map')
names=set()
for line in sp.check_output([tools+'nm','-g','--defined-only',source],text=True).splitlines():
    parts=line.split()
    if len(parts)==3 and parts[1] in ('T','D','B','R','C','S','G') and not parts[2].startswith(('.', '__gnu_')):
        names.add(parts[2])
assert 'retro_run' in names
mapping.write_bytes(''.join(f'{name} {prefix}_{name}\n' for name in sorted(names)).encode())
sp.run([tools+'objcopy','-R','.drectve','--redefine-syms='+str(mapping),source,output],check=True)
