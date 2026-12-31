"""Integration test for the built DLL in a disposable copy of OBS 31.1.2."""
import ctypes as c, ctypes.wintypes as w, json, os, shutil, time, uuid, wave, subprocess
from pathlib import Path
import numpy as np
import sys
sys.stdout.reconfigure(encoding='utf-8')
lab=Path(__file__).resolve().parent/'lab'
app=lab/'portable'
cfg=app/'config/obs-studio'
out=lab/('測試 '+str(time.time_ns()))
out.mkdir(parents=True)
def write(rel,s,enc='utf-8'):
    p=cfg/rel
    p.parent.mkdir(parents=True,exist_ok=True)
    p.write_text(s,encoding=enc)

plugins=app/'obs-plugins/64bit'
assert (app/'bin/64bit/obs64.exe').is_file() and not app.is_symlink()
for p in plugins.glob('*.dll'):
    if p.stem not in {'obs-ffmpeg','obs-filters','obs-outputs','obs-transitions','obs-x264','rtmp-services','image-source','audio-take','zz-audio-test'}:
        p.rename(p.with_suffix('.off'))
baseline='--baseline' in sys.argv
if baseline:
    if (plugins/'zz-audio-test.dll').exists():
        (plugins/'zz-audio-test.dll').replace(plugins/'zz-audio-test.off')
    if (plugins/'audio-take.dll').exists():
        (plugins/'audio-take.dll').replace(plugins/'audio-take.off')
else:
    shutil.copy2(lab.parent/'build/audio-take.dll',plugins/'audio-take.dll')
    shutil.copy2(lab.parent/'build/zz-audio-test.dll',plugins/'zz-audio-test.dll')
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
write('basic/profiles/Test/basic.ini','''[General]
Name=Test
[Audio]
SampleRate=48000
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
        a.setparams((2,2,48000,0,'NONE','NONE'))
        x=np.arange(48000*60)
        a.writeframes(np.repeat(np.rint(8192*np.sin(x*(freq*2*np.pi/48000))).astype('<i2'),2).tobytes())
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
        print('test exit',proc.wait(65))
        wins={}
    for _ in range(90):
        if not baseline: break
        wins=windows(proc.pid)
        if baseline and any(x.startswith("OBS 31.") for x in wins):
            time.sleep(3)
            assert '純音訊錄製' not in windows(proc.pid)
            sys.exit(0)
        if '純音訊錄製' in wins or proc.poll()!=None: break
        time.sleep(.2)
finally:
    for title,win in windows(proc.pid).items():
        if title.startswith('OBS ') and '31.1.2' in title:
            u.PostMessageW(win,0x10,0,0)
    try: print('exit',proc.wait(6),flush=True)
    except subprocess.TimeoutExpired:
        print('Still open',windows(proc.pid))
        proc.terminate() # only this isolated test child
        proc.wait()

def mp3samples(p):
    dll=Path(os.environ['ProgramFiles'])/'Audacity/mpg123.dll'
    d=c.CDLL(str(dll))
    assert d.mpg123_init()==0
    d.mpg123_new.restype=c.c_void_p
    ctx=c.c_void_p(d.mpg123_new(None,None))
    data=p.read_bytes()
    assert ctx and d.mpg123_open_feed(ctx)==0
    assert d.mpg123_feed(ctx,data,len(data))==0
    n=c.c_size_t()
    buf=c.create_string_buffer(65536)
    pcm=bytearray()
    while True:
        code=d.mpg123_read(ctx,buf,len(buf),c.byref(n))
        pcm+=buf.raw[:n.value]
        if code==-11:
            hz=c.c_long(); channels=c.c_int(); enc=c.c_int()
            assert d.mpg123_getformat(ctx,c.byref(hz),c.byref(channels),c.byref(enc))==0
            assert (hz.value,channels.value,enc.value)==(48000,2,208)
        elif code in (-10,-12): break
        else: assert code==0,code
    d.mpg123_delete(ctx)
    return np.frombuffer(pcm,dtype='<i2').astype(float)/32768
def flacsamples(p,bits):
    header=p.read_bytes()[:42]
    assert header[:4]==b'fLaC'
    descriptor=int.from_bytes(header[18:26],'big')
    assert (descriptor>>44,1+((descriptor>>41)&7),1+((descriptor>>36)&31))==(48000,2,bits)
    count=descriptor&((1<<36)-1)
    assert 0<count<48000*5
    class Info(c.Structure):
        _fields_=[('frames',c.c_int64)]+[(k,c.c_int) for k in ('rate','channels','format','sections','seekable')]
    d=c.CDLL(str(Path(os.environ['ProgramFiles'])/'Audacity/sndfile.dll'))
    d.sf_wchar_open.restype=c.c_void_p
    info=Info()
    f=c.c_void_p(d.sf_wchar_open(str(p),0x10,c.byref(info)))
    assert f and (info.frames,info.rate,info.channels)==(count,48000,2)
    pcm=np.empty(count*2,dtype='<f4')
    d.sf_readf_float.restype=c.c_int64
    assert d.sf_readf_float(f,c.c_void_p(pcm.ctypes.data),c.c_int64(count))==count
    assert d.sf_close(f)==0
    return pcm.astype(float)
expected=['wav-24','mp3-128','mp3-96','mp3-160','mp3-192','mp3-256','mp3-320','wav-16','flac-16','flac-24','wav-24']
ok=[]
groups={}
for p in sorted(out.iterdir()):
    group=groups.setdefault((p.stem[:-3],p.suffix),{})
    codec,quality=expected[len(groups)-1].split('-')
    quality=int(quality)
    assert p.suffix=='.'+codec
    if p.suffix=='.wav':
        with wave.open(str(p),'rb') as a:
            assert a.getparams()[:3]==(2,quality//8,48000)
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
            offset+=144000*kbps//48000+((data[offset+2]>>1)&1)
        assert offset==len(data)
        samples=mp3samples(p)
    ch=samples.reshape(-1,2)
    assert len(ch)>48000 and np.max(np.abs(ch[:,0]-ch[:,1]))<.001
    x=ch[16000:64000,0]
    amps=np.abs(np.fft.rfft(x))[[440,1700]]*2/len(x)
    track=int(p.stem[-1])
    group[track]=ch[:,0]
    print(p.name,quality,round(len(ch)/48000,3),amps,flush=True)
    target=[.25*10**(-6/20) if track in (1,2) else 0,.25 if track in (1,3) else 0]
    if len(groups)==len(expected):
        target=[.25*10**(-12/20) if track in (1,4,6) else 0,.25 if track in (1,2,3,5,6) else 0]
    ok.append(np.allclose(amps,target,atol=.0005,rtol=.04))
assert len(ok)==20 and all(ok) and proc.returncode==0 and len(ch)>48000*5.3,ok
assert [len(g) for g in groups.values()]==[3,3]+[1]*8+[6]
for (_,suffix),g in groups.items():
    if len(g)==1: continue
    assert len(set(map(len,g.values())))==1
    residual=np.sqrt(np.mean(((g[1]-g[2]-g[3]) if len(g)==3 else (g[1]-g[4]-g[5]))**2))
    print(suffix,'alignment residual',residual)
    assert residual < (.000001 if suffix=='.wav' else .003)
raw=np.fromfile(lab/'original.raw',dtype='<f4').reshape(3,48000)
amps=np.abs(np.fft.rfft(raw,axis=1))[:,[440,1700]]*2/48000
print("OBS concurrent output",amps)
assert np.allclose(amps,[[.1253,.25],[.1253,0],[0,.25]],atol=.001,rtol=.04)
print('PASS')
