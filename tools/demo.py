"""Generate a fresh SD tree from tracked metadata and test tones."""
from pathlib import Path
import math
import shutil
import struct
import sys
import wave
import tones

root = Path(sys.argv[1] if len(sys.argv)>1 else 'build/SD') / 'BTRACK'
if root.exists():
    sys.exit(f'{root} already exists. Choose a new output directory.')
shutil.copytree(Path(__file__).resolve().parents[1]/'examples/BTRACK', root)
tones.main(root/'library/0001/audio.wav')
for index, (channels, seconds) in enumerate([(2,6),(8,8),(1,4),(2,4)], 2):
    with wave.open(str(root/f'library/{index:04}/audio.wav'), 'wb') as out:
        out.setparams((channels,2,44100,0,'NONE','NONE'))
        for sec in range(seconds):
            channel = sec % channels
            freq = 400 + 100*channel
            data = bytearray(44100*channels*2)
            for i in range(44100):
                env = min(1,i/882,(44099-i)/882)
                value = round(2000*env*math.sin(2*math.pi*freq*i/44100))
                struct.pack_into('<h',data,(i*channels+channel)*2,value)
            out.writeframes(data)
print(root.resolve())
