"""Integration test for the built plugin in a disposable copy of OBS."""
import ctypes as c, ctypes.wintypes as w, json, os, shutil, time, uuid, wave, subprocess
from pathlib import Path
import numpy as np
import argparse, sys, tempfile
sys.stdout.reconfigure(encoding='utf-8')
root=Path(__file__).resolve().parent
lab=root/'lab'
parser=argparse.ArgumentParser()
parser.add_argument('--obs',choices=['31.1.2','32.0.4','32.1.2','32.2.2','33.0.3','33.1.0'],default='31.1.2')
parser.add_argument('--44100',action='store_true',dest='low_rate')
parser.add_argument('--installer-only',action='store_true')
parser.add_argument('--baseline',action='store_true')
args=parser.parse_args()
version=args.obs
modern=version.startswith('33.')
app=lab/('portable' if version=='31.1.2' else 'obs-'+version)
if not app.is_dir() or lab.is_junction() or lab.is_symlink() or app.is_junction() or app.is_symlink():
    sys.exit(f'Expected a disposable local copy of OBS in {app} (Python 3.12+)')
if any(p.is_symlink() or p.is_junction() or (p.is_file() and p.stat().st_nlink>1)
       for p in app.rglob('*')):
    sys.exit('Only real copies are safe for destructive integration testing')
lab=lab/('results-'+version)
if lab.is_symlink() or lab.is_junction():
    sys.exit('Unsafe test output directory')
cfg=app/'config/obs-studio'
out=lab/('測試 '+str(time.time_ns()))
out.mkdir(parents=True)
def write(rel,s,enc='utf-8'):
    p=cfg/rel
    p.parent.mkdir(parents=True,exist_ok=True)
    p.write_text(s,encoding=enc)

plugins=app/('plugins/audio-take' if modern else 'obs-plugins/64bit')
driver=app/'plugins/zz-audio-test' if modern else plugins
if not args.baseline or args.installer_only:
    setup=root/'build/obs-audio-recorder-setup.exe'
    plugin=plugins/'audio-take.dll'
    ff8=version in {'32.2.2','33.0.3','33.1.0'}
    expected_dll='audio-take-ff8.dll' if ff8 else 'audio-take.dll'
    expected_bytes=(root/'build'/expected_dll).read_bytes()
    # Model an update leaving stale libraries behind. Never launch this stub.
    with tempfile.TemporaryDirectory(dir=lab) as tmp:
        stub=Path(tmp)
        binary=stub/'bin/64bit'
        binary.mkdir(parents=True)
        (stub/'portable_mode.txt').touch()
        for name in ('obs64.exe','obs.dll'):
            shutil.copyfile(app/'bin/64bit'/name,binary/name)
        for name in ('Qt6Widgets.dll','avformat-61.dll','avformat-62.dll','obs-frontend-api.dll','avcodec-61.dll','avcodec-62.dll','avutil-59.dll','avutil-60.dll'):
            (binary/name).touch()
        command=[str(setup),'--portable',tmp,'--quiet']
        subprocess.run(command,check=True,timeout=10)
        installed=stub/plugin.relative_to(app)
        assert installed.read_bytes()==expected_bytes
        (binary/('avcodec-62.dll' if ff8 else 'avcodec-61.dll')).unlink()
        assert subprocess.run(command,timeout=10).returncode==2
        assert installed.read_bytes()==expected_bytes
    if args.installer_only:
        print('PASS',version,'stale and missing codec libraries')
        sys.exit(0)
if modern:
    (driver/'data').mkdir(parents=True,exist_ok=True)
assert (app/'bin/64bit/obs64.exe').is_file() and not app.is_symlink()
for p in (() if modern else plugins.glob('*.dll')):
    if p.stem not in {'obs-ffmpeg','obs-filters','obs-outputs','obs-transitions','obs-x264','rtmp-services','image-source','audio-take','zz-audio-test'}:
        p.rename(p.with_suffix('.off'))
baseline=args.baseline
if baseline:
    if (driver/'zz-audio-test.dll').exists():
        (driver/'zz-audio-test.dll').replace(driver/'zz-audio-test.off')
    if (plugins/'audio-take.dll').exists():
        (plugins/'audio-take.dll').replace(plugins/'audio-take.off')
else:
    (app/'portable_mode.txt').touch()
    for i in range(3):
        if i==1:
            old=root/'build/audio-take-v5.dll'
            previous=old.read_bytes() if old.is_file() else b'test upgrade fixture'
            plugin.write_bytes(previous)
        subprocess.run([str(setup),'--portable',str(app),'--quiet'],check=True,timeout=10)
        assert plugin.read_bytes()==expected_bytes
        if i==0: backups=set(plugins.glob('audio-take.*.bak'))
        if i>=1:
            new=set(plugins.glob('audio-take.*.bak'))-backups
            assert len(new)==1 and next(iter(new)).read_bytes()==previous
    shutil.copy2(root/'build/zz-audio-test.dll',driver/'zz-audio-test.dll')
    os.environ['AUDIO_TAKE_TEST_DIR']=str(lab)
(app/'portable_mode.txt').touch()
settings='''[General]
EnableAutoUpdates=false
FirstRun=true
LastVersion=520159234
Pre31Migrated=true
ConfirmOnExit=false
[Basic]
Profile=Test
ProfileDir=Test
SceneCollection=Test
SceneCollectionFile=Test.json
ConfigOnNewProfile=false
[BasicWindow]
PreviewEnabled=false
SysTrayEnabled=false
'''
write('global.ini',settings)
write('user.ini',settings)
rate=44100 if args.low_rate else 48000
write('basic/profiles/Test/basic.ini',f'''[General]
Name=Test
[Audio]
SampleRate={rate}
ChannelSetup=Stereo
[Video]
BaseCX=320
BaseCY=240
OutputCX=320
OutputCY=240
FPSCommon=30
[Output]
Mode=Advanced
[AdvOut]
RecType=Standard
RecTracks=7
RecFormat2=hybrid_mp4
Encoder=obs_x264
RecEncoder=obs_x264
[SimpleOutput]
StreamEncoder=x264
RecEncoder=x264
''')
write('plugin_config/audio-take/settings.ini',f'[Audio]\nDirectory={out}\nTrack=2\nMP3=0\n','utf-16')
def source(name,kind,**kwargs):
    return dict(name=name,id=kind,versioned_id=kind,uuid=str(uuid.uuid4()),**kwargs)
items=[]
sources=[]
for i,freq in enumerate([440,1700],1):
    path=lab/f'tone{i}.wav'
    with wave.open(str(path),'wb') as a:
        a.setparams((2,2,rate,0,'NONE','NONE'))
        x=np.arange(rate*110)
        a.writeframes(np.repeat(np.rint(8192*np.sin(x*(freq*2*np.pi/rate))).astype('<i2'),2).tobytes())
    filters=[source('Attenuate','gain_filter',settings={'db':-6.0},enabled=True)] if i==1 else []
    s=source(f'Tone{i}','ffmpeg_source',settings=dict(local_file=path.as_posix(),is_local_file=True,looping=True),mixers=1|(1<<i),volume=1.0,muted=False,filters=filters)
    sources.append(s)
    items.append(dict(name=s['name'],id=i,source_uuid=s['uuid'],visible=True))
sources.append(source('Bench','scene',settings=dict(items=items,id_counter=2)))
write('basic/scenes/Test.json',json.dumps(dict(name='Test',sources=sources,current_scene='Bench',current_program_scene='Bench',scene_order=[dict(name='Bench')])))
u=c.windll.user32
enum=c.WINFUNCTYPE(w.BOOL,w.HWND,w.LPARAM)
def windows(pid):
    result={}
    @enum
    def callback(h,l):
        p=w.DWORD()
        u.GetWindowThreadProcessId(h,c.byref(p))
        if p.value==pid:
            title=c.create_unicode_buffer(256)
            u.GetWindowTextW(h,title,256)
            if title.value: result[title.value]=h
        return True
    u.EnumWindows(callback,0)
    return result
bin=app/'bin/64bit'
proc=subprocess.Popen([str(bin/'obs64.exe'),'--portable','--multi','--disable-shutdown-check','--disable-missing-files-check'],cwd=bin,creationflags=subprocess.CREATE_NO_WINDOW)
print('Portable OBS',proc.pid,out,flush=True)
time.sleep(1)
try:
    if not baseline:
        print('test exit',proc.wait(110))
        wins={}
    for _ in range(90):
        if not baseline: break
        wins=windows(proc.pid)
        if baseline and any(x.startswith("OBS "+version) for x in wins):
            time.sleep(3)
            assert '純音訊錄製' not in windows(proc.pid)
            sys.exit(0)
        if '純音訊錄製' in wins or proc.poll()!=None: break
        time.sleep(.2)
finally:
    for title,win in windows(proc.pid).items():
        if title.startswith('OBS ') and version in title:
            u.PostMessageW(win,0x10,0,0)
    try: print('exit',proc.wait(6),flush=True)
    except subprocess.TimeoutExpired:
        print('Still open',windows(proc.pid))
        proc.terminate() # only this isolated test child
        proc.wait()

import soundfile as sf
def decode(p):
    x,hz=sf.read(str(p),always_2d=True)
    assert hz==rate and x.shape[1]==2
    return x.reshape(-1)
def flacsamples(p,bits):
    header=p.read_bytes()[:42]
    assert header[:4]==b'fLaC'
    descriptor=int.from_bytes(header[18:26],'big')
    assert (descriptor>>44,1+((descriptor>>41)&7),1+((descriptor>>36)&31))==(rate,2,bits)
    count=descriptor&((1<<36)-1)
    assert 0<count<48000*5,count
    pcm=decode(p)
    assert len(pcm)==2*count
    return pcm
expected=['wav-24','mp3-128','mp3-96','mp3-160','mp3-192','mp3-256','mp3-320','wav-16','flac-16','flac-24','wav-24']
ok=[]
groups={}
for p in sorted(out.iterdir()):
    if p.stem.count('_T')!=1 or p.suffix in ('.mka','.mp4'): continue
    group=groups.setdefault((p.stem[:-3],p.suffix),{})
    codec,quality=expected[len(groups)-1].split('-')
    quality=int(quality)
    assert p.suffix=='.'+codec
    if p.suffix=='.wav':
        with wave.open(str(p),'rb') as a:
            assert a.getparams()[:3]==(2,quality//8,rate)
            buf=a.readframes(a.getnframes())
            if quality==16:
                samples=np.frombuffer(buf,dtype='<i2').astype(float)/32768
            else:
                v=np.frombuffer(buf,dtype=np.uint8).reshape(-1,3).astype(np.int32)
                samples=((v[:,2]<<24)|(v[:,1]<<16)|(v[:,0]<<8))/2147483648
    elif p.suffix=='.flac':
        samples=flacsamples(p,quality)
    else:
        assert p.suffix=='.mp3'
        data=p.read_bytes()
        offset=0
        while offset<len(data):
            assert data[offset]==255 and data[offset+1]&254==250
            kbps=[0,32,40,48,56,64,80,96,112,128,160,192,224,256,320][data[offset+2]>>4]
            assert kbps==quality
            offset+=144000*kbps//rate+((data[offset+2]>>1)&1)
        assert offset==len(data)
        samples=decode(p)
    ch=samples.reshape(-1,2)
    assert len(ch)>48000 and np.max(np.abs(ch[:,0]-ch[:,1]))<.001
    x=ch[rate//3:rate//3+rate,0]
    amps=np.abs(np.fft.rfft(x))[[440,1700]]*2/len(x)
    track=int(p.stem[-1])
    group[track]=ch[:,0]
    print(p.name,quality,round(len(ch)/rate,3),amps,flush=True)
    target=[.25*10**(-6/20) if track in (1,2) else 0,.25 if track in (1,3) else 0]
    if len(groups)==len(expected):
        target=[.25*10**(-12/20) if track in (1,4,6) else 0,.25 if track in (1,2,3,5,6) else 0]
    ok.append(np.allclose(amps,target,atol=.0005,rtol=.04))
assert len(ok)==20 and all(ok) and proc.returncode==0 and len(ch)>rate*5.3,ok
assert [len(g) for g in groups.values()]==[3,3]+[1]*8+[6]
for (_,suffix),g in groups.items():
    if len(g)==1: continue
    assert len(set(map(len,g.values())))==1
    residual=np.sqrt(np.mean(((g[1]-g[2]-g[3]) if len(g)==3 else (g[1]-g[4]-g[5]))**2))
    print(suffix,'alignment residual',residual)
    assert residual < (.000001 if suffix=='.wav' else .003)
raw=np.fromfile(lab/'original.raw',dtype='<f4').reshape(3,48000)
amps=np.abs(np.fft.rfft(raw[:,:rate],axis=1))[:,[440,1700]]*2/rate
print("OBS concurrent output",amps)
assert np.allclose(amps,[[.1253,.25],[.1253,0],[0,.25]],atol=.001,rtol=.04)
def read_tracks(path,codec,ids):
    import av
    decoded=[]
    with av.open(str(path)) as container:
        streams=container.streams.audio
        assert not container.streams.video
        assert len(streams)==len(ids),(path,len(streams))
        for stream,number in zip(streams,ids):
            assert stream.codec_context.name.startswith(codec),(path,stream.codec_context.name)
            assert stream.rate==rate and stream.channels==2
            if path.suffix in ('.mka','.mp4'):
                assert 'OBS T'+str(number) in stream.metadata.values(),stream.metadata
    for i in range(len(ids)):
        with av.open(str(path)) as src:
            arrays=[]
            for frame in src.decode(audio=i):
                x=frame.to_ndarray()
                x=x.T if frame.format.is_planar else x.reshape(-1,2)
                if x.dtype.kind=='i':
                    x=x.astype(float)/float(2**(x.dtype.itemsize*8-1))
                arrays.append(x)
            decoded.append(np.concatenate(arrays))
    assert len(set(map(len,decoded)))==1
    return np.column_stack(decoded)
joined=[p for p in sorted(out.iterdir()) if p.stem.count('_T')!=1 or p.suffix in ('.mka','.mp4')]
cases=[('mka','mp3','123'),('mp4','aac','123'),('wav','PCM_24','123'),('flac','PCM_24','123'),
       ('mka','flac','23'),('mp3','mp3','0'),('mka','flac','123456'),('wav','PCM_16','123456'),
       ('mka','mp3','123456'),('mp4','aac','123456')]
assert len(joined)==len(cases),(len(joined),joined)
for p,(ext,codec,ids) in zip(joined,cases):
    assert p.suffix=='.'+ext
    assert p.stem.endswith('_Mix' if ids=='0' else ''.join('_T'+i for i in ids))
    if ext in ('wav','flac'):
        assert sf.info(str(p)).subtype==codec
        samples,hz=sf.read(str(p),always_2d=True)
        assert hz==rate
    else:
        samples=read_tracks(p,codec,ids)
    assert samples.shape[1]==2*len(ids) and len(samples)>rate*1.4
    x=samples[rate//3:rate//3+rate,:]
    amps=np.abs(np.fft.rfft(x,axis=0))[[440,1700],:]*2/rate
    print('Single file',p.name,codec,samples.shape,p.stat().st_size,flush=True)
    for i,number in enumerate(ids):
        if ids=='0': target=[.25*10**(-6/20)/2,.125]
        elif len(ids)==6:
            target=[.25*10**(-12/20) if number in '146' else 0,.25 if number in '12356' else 0]
        else:
            target=[.25*10**(-6/20) if number in '12' else 0,.25 if number in '13' else 0]
        for side in (0,1):
            a=amps[:,2*i+side]
            assert np.allclose(a,target,atol=.001,rtol=.055),(p,i,side,a,target)
    if ids=='123' or len(ids)==6:
        i,j=(2,4) if ids=='123' else (6,8)
        residual=np.sqrt(np.mean((x[:,0]-x[:,i]-x[:,j])**2))
        assert residual<(.01 if codec in ('mp3','aac') else .00005),(p,residual)
    if codec=='mp3':
        kbps=p.stat().st_size*8*rate/len(samples)/1000/len(ids)
        assert abs(kbps/(128 if len(ids)==6 else 192)-1)<.08,kbps

print('PASS')
