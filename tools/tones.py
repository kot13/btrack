"""Generate BT12.WAV using Python 3 standard library only."""
import math, struct, sys
from pathlib import Path
rate=44100
freqs=(400,500,600,700,800,900,1000,1100,1200,1300,1400,1500,1600,1700,1800,1900)
def tone(fp,seconds,channels,sync=False):
    frames=round(rate*seconds)
    period=441
    table=[tuple(2600*math.sin(2*math.pi*(800 if sync else f)*i/rate) if ch in channels else 0
                 for ch,f in enumerate(freqs)) for i in range(period)]
    def packed(i,g):
        return struct.pack('<16h',*(round(x*g) for x in table[i%period]))
    fade=441
    for i in range(fade): fp.write(packed(i,(1-math.cos(math.pi*i/fade))/2))
    periodBytes=b''.join(packed(i,1) for i in range(period))
    assert frames%period==0
    for _ in range(frames//period-2):fp.write(periodBytes)
    for i in range(fade):fp.write(packed(i,(1+math.cos(math.pi*i/fade))/2))
def marker(fp):
    fp.write(bytes(rate*32//4))
    tone(fp,.1,range(16),True)
    fp.write(bytes(rate*32*65//100))
def main(path):
    n=rate*41*32
    fmt=struct.pack('<HHIIHHHHI',65534,16,rate,rate*32,32,16,22,16,0)+bytes.fromhex('0100000000001000800000aa00389b71')
    with path.open('xb') as fp:
        fp.write(b'RIFF'+struct.pack('<I',n+504)+b'WAVEfmt '+struct.pack('<I',40)+fmt)
        fp.write(b'JUNK'+struct.pack('<I',436)+bytes(436)+b'data'+struct.pack('<I',n))
        assert fp.tell()==512
        marker(fp)
        for i in range(16): tone(fp,1,[i])
        tone(fp,23,range(16))
        marker(fp)
        assert fp.tell()==512+n
if __name__=='__main__':main(Path(sys.argv[1] if len(sys.argv)>1 else 'BT12.WAV'))
