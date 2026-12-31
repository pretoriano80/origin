"""Load the actual optional decoder with a bounded in-memory Range source."""
import ctypes as c
from pathlib import Path
import re
import sys

reader = c.CFUNCTYPE(c.c_int, c.c_void_p, c.c_int64, c.c_void_p, c.c_int, c.POINTER(c.c_int64))
lib = c.CDLL(sys.argv[1])
def call(name, result, *args):
    f = getattr(lib, name)
    f.argtypes, f.restype = args, result
    return f
sp_open = call('sp_open_v2', c.c_void_p, reader, c.c_void_p)
sp_need = call('sp_need_v2', c.c_int, c.c_void_p)
sp_frame = call('sp_frame_v2', c.c_int, c.c_void_p, c.c_double, c.c_void_p)
sp_close = call('sp_close_v2', None, c.c_void_p)
sp_why = call('sp_why_v2', c.c_char_p)

class Film:
    def __init__(self, data):
        self.reads, self.fail = [], False
        @reader
        def read(_, at, dst, n, size):
            if self.fail or at < 0:
                return -1
            size[0] = len(data)
            part = data[at:at+min(n, 512 << 10)] # (what the app gives at once)
            self.reads.append(len(part))
            c.memmove(dst, part, len(part))
            return len(part)
        self.read = read
        self.f = sp_open(read, None)
    def frame(self, seconds):
        self.reads.clear()
        pixels = c.create_string_buffer(192 * 108 * 3)
        ok = sp_frame(self.f, seconds, pixels)
        assert sum(self.reads) <= 3 * 1024 * 1024
        assert ok or sp_why()
        return pixels.raw if ok else None

red = lambda p: p and p[0] > 180 and p[2] < 60
blue = lambda p: p and p[2] > 180 and p[0] < 60
# the index of a long film: within what the app lets it read (seekpreview.h), in pieces it gives, and then a picture is
# one small read
define = lambda n: eval(re.search(rf'#define {n} (.+)', Path('src/core/seekpreview.h').read_text())[1])
long = Path(sys.argv.pop()).read_bytes()
film = Film(long)
assert film.f, sp_why()
assert len(film.reads) <= define('SP_OPEN_READS') // 2 and 6 << 20 < sum(film.reads) < define('SP_OPEN_BYTES')
assert max(film.reads) == 512 << 10
assert red(film.frame(200)) and film.reads == [128 << 10]
sp_close(film.f)
print('the index of a long MP4 film OK')
for name in sys.argv[2:]:
    data = Path(name).read_bytes()
    film = Film(data)
    assert film.f and 0 < sp_need(film.f) < 60, name
    assert red(film.frame(1)) and blue(film.frame(4)) and red(film.frame(0)), name
    film.fail = True # a read given up: the film stays usable
    assert film.frame(4) is None
    film.fail = False
    assert blue(film.frame(4)), name
    sp_close(film.f)
    assert not Film(data[:32]).f and sp_why()
    print(name, 'two distinct keyframes, read failures and going on after them OK')
