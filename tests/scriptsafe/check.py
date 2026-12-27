#!/usr/bin/env python3
"""check.py ROOT: a script that deletes a folder named from an option ("rm -rf "$1/home"", or a variable made from $1) must stop
when that option is missing: "set -u", or ${1:?} where it is read. Without it the path becomes /home."""
import os, re, sys

RM = re.compile(r'\brm\s+(?:-\w+\s+|--\s+)*-?\w*[rR]\w*\s+(?:--\s+)?([^;|&\n]*)')
REF = re.compile(r'\$\{?(\w+)(:?[-?+])?')
ASSIGN = re.compile(r'(?:^|[;\s(])(\w+)=("(?:[^"\\]|\\.)*"|\S+)')


def risky(text):
    code = '\n'.join(re.sub(r'(^|\s)#.*', '', l) for l in text.split('\n'))
    if re.search(r'(?:^|[;\n])\s*set\s+-\w*u|set -o nounset', code):
        return []
    from_option = set('123456789')

    def tainted(s):
        return any(n in from_option and op not in (':?', ':-') for n, op in REF.findall(s))

    grew = True
    while grew:
        grew = False
        for name, value in ASSIGN.findall(code):
            if name not in from_option and tainted(value):
                from_option.add(name)
                grew = True
    return [m.group(0).strip() for m in RM.finditer(code) if re.search(r'-\w*[rR]', m.group(0)) and tainted(m.group(1))]


def main():
    # the check itself, on text alone: the script that deleted /home, and ways to write it safely
    bad = 'O="$3"; H="$O/home"\nrm -rf "$H" "$O"/*.log\n'
    assert risky(bad) and risky('rm -rf "$1/x"') and risky('rm -fr -- $1')
    assert not risky('set -eu\n' + bad) and not risky('O="${3:?}"; rm -rf "$O/home"') and not risky('O=$(mktemp -d); rm -rf "$O"')
    root, n, found = sys.argv[1], 0, 0
    for top in ('tests', 'tools', 'packaging', 'scroll_test.sh'):
        path = os.path.join(root, top)
        files = [path] if os.path.isfile(path) else [os.path.join(d, f) for d, _, fs in os.walk(path) for f in fs]
        for f in sorted(files):
            if not f.endswith('.sh'):
                continue
            n += 1
            for line in risky(open(f, encoding='utf-8').read()):
                found += 1
                print('FAIL %s: deletes a path made from an option that may be missing: %s' % (os.path.relpath(f, root), line))
    print('%d scripts, %d unsafe' % (n, found))
    sys.exit(1 if found else 0)


main()
