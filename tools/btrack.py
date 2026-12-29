"""BTrack 14. Python 3, no dependencies. New files only."""
from pathlib import Path
import argparse, json, shutil, struct, re, sys, tempfile

def check(ok, msg):
    if not ok:
        raise ValueError(msg)

def inspect(path):
    with path.open('rb') as f:
        riff, length, kind = struct.unpack('<4sI4s', f.read(12))
        end = length + 8
        check(riff == b'RIFF' and kind == b'WAVE' and end <= min(4294967295, path.stat().st_size), 'Invalid RIFF/WAVE')
        channels = 0
        while f.tell()+8 <= end:
            key, n = struct.unpack('<4sI', f.read(8))
            after = f.tell()+n+(n&1)
            check(after <= end, 'Truncated WAV')
            if key == b'fmt ':
                check(not channels and n >= 16, 'Invalid fmt')
                fmt = f.read(min(n,40))
                tag,channels,rate,bps,stride,bits = struct.unpack('<HHIIHH',fmt[:16])
                check(1 <= channels <= 16 and rate == 44100 and bits == 16 and stride == 2*channels and bps == rate*stride, 'Use PCM16 44100 Hz, 1..16 channels')
                if tag == 65534:
                    check(n>=40 and 22<=int.from_bytes(fmt[16:18],'little')<=n-18 and fmt[18:20]==b'\x10\0' and fmt[24:]==bytes.fromhex('0100000000001000800000aa00389b71'), 'Unsupported extensible WAV')
                else:
                    check(tag == 1, 'Expected integer PCM')
            if key == b'data':
                check(channels and n and n%stride==0, 'Invalid data chunk')
                return channels, n//stride
            f.seek(after)
        raise ValueError('Missing data chunk')

def name(s,limit=80):
    check(len(s.encode())<=limit and all(ord(c)>=32 for c in s), 'Invalid or too long text')
    return s

def dump(data):
    raw=json.dumps(data,ensure_ascii=False,indent=2)+'\n'
    check(len(raw.encode())<=8192, 'JSON exceeds 8192 bytes')
    return raw

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder',type=Path,help='BTRACK folder')
    subs=p.add_subparsers(dest='command',required=True)
    subs.add_parser('list')
    a=subs.add_parser('add')
    a.add_argument('wav',type=Path)
    a.add_argument('--title')
    a.add_argument('--artist',default='')
    a.add_argument('--id')
    a=subs.add_parser('playlist')
    a.add_argument('filename')
    a.add_argument('title')
    a.add_argument('tracks',nargs='+')
    a.add_argument('--auto',action='store_true')
    args=p.parse_args()
    lib=args.folder/'library'
    lists=args.folder/'playlists'
    check(lib.is_dir() and lists.is_dir(),'Choose BTRACK containing library/ and playlists/')
    ids=sorted(d.name for d in lib.iterdir() if d.is_dir() and re.fullmatch('[0-9]{4}',d.name))
    if args.command=='list':
        for i in ids:
            t=json.loads((lib/i/'track.json').read_text(encoding='utf-8'))
            ch,frames=inspect(lib/i/'audio.wav')
            print(i, t['title'],t.get('artist',''),ch,'CH',round(frames/44100,2),'s')
        for d in sorted(lists.glob('*.json')):
            if not d.name.startswith('.'):
                print(d.name,json.loads(d.read_text(encoding='utf-8')))
    elif args.command=='add':
        ch,_=inspect(args.wav)
        check(len(ids)<256,'Library full')
        i=args.id or next(f'{k:04d}' for k in range(1,10000) if f'{k:04d}' not in ids)
        check(re.fullmatch('[0-9]{4}',i) and not (lib/i).exists(),'Choose a new four-digit ID')
        routes=[195] if ch==1 else [65,130] if ch==2 else [1<<(k%8) for k in range(ch)]
        meta=dump(dict(id=i,title=name(args.title or args.wav.stem),artist=name(args.artist,64),channels=[f'CH {j+1}' for j in range(ch)],routes=routes,repeat=False))
        with tempfile.TemporaryDirectory(prefix='.import-',dir=lib) as work:
            folder=Path(work)/i
            folder.mkdir()
            shutil.copyfile(args.wav,folder/'audio.wav')
            (folder/'track.json').write_text(meta,encoding='utf-8')
            folder.rename(lib/i)
        print('Added',i)
    else:
        check(re.fullmatch('[A-Za-z0-9_-]{1,48}',args.filename),'Use letters, digits, - or _ without extension')
        check(args.title and len(args.tracks)<=128 and all(i in ids for i in args.tracks),'Use 1..128 existing IDs and a title')
        check(sum(d.suffix.lower()=='.json' and not d.name.startswith('.') for d in lists.iterdir())<24,'Playlist limit reached')
        raw=dump({'title':name(args.title),'auto':args.auto,'tracks':args.tracks})
        out=lists/(args.filename+'.json')
        with out.open('x',encoding='utf-8') as f:
            f.write(raw)
        print('Created',out)
if __name__=='__main__':
    try: main()
    except (OSError,ValueError,KeyError,struct.error) as error:
        sys.exit(str(error))
