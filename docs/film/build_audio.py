"""Deterministic 54s / 130 BPM kinetic launch score, numpy and stdlib only.

Render with python build_audio.py. Master gain is calibrated with ffmpeg ebur128.
No samples, external APIs, voice, or broadband whoosh layers.
"""
from pathlib import Path
import math
import wave
import numpy as np

SR=48000
DURATION=54.0
BPM=130
BEAT=60/BPM
N=int(SR*DURATION)
MASTER_DB=4.2
RNG=np.random.default_rng(1303098)

def clock(d):return np.arange(round(d*SR),dtype=np.float64)/SR
def hz(m):return 440*2**((m-69)/12)
def envelope(t,decay,attack=.002):
    e=np.minimum(1,t/attack)*np.exp(-t/decay)
    e*=np.minimum(1,np.maximum(0,(t[-1]-t)/.012))
    return e

def pluck(m,d=.32,bright=1):
    t=clock(d);f=hz(m);e=envelope(t,.10 if bright else .19)
    return (np.sin(2*np.pi*f*t+.45*np.exp(-t/.025)*np.sin(2*np.pi*f*3*t))+
            .22*np.sin(2*np.pi*f*3.98*t)*np.exp(-t/.025))*e

def rhodes(m,d=.36):
    t=clock(d);p=2*np.pi*hz(m)*t
    return np.sin(p+.7*np.exp(-t/.055)*np.sin(2*p))*envelope(t,.16)

def bass(m,d=.23):
    t=clock(d);p=2*np.pi*hz(m)*t
    return (np.sin(p)+.25*np.sin(2*p)+.08*np.sin(3*p))*envelope(t,.12,.006)

def kick():
    t=clock(.21);p=2*np.pi*np.cumsum(49+100*np.exp(-t/.018))/SR
    return np.sin(p)*envelope(t,.057,.001)+.08*np.sin(2*np.pi*900*t)*np.exp(-t/.004)

def rim():
    t=clock(.09)
    return (np.sin(2*np.pi*1720*t)+.5*np.sin(2*np.pi*2340*t)+.2*np.sin(2*np.pi*450*t))*envelope(t,.012,.0008)

def hat(velocity=1):
    t=clock(.047)
    # Metallic partials keep the sixteenth notes crisp without a noise wash.
    return sum(np.sin(2*np.pi*f*t) for f in [4870,6173,7433,8917])/4*envelope(t,.009,.0006)*velocity

def key(pitch=1):
    t=clock(.036)
    noise=RNG.standard_normal(len(t));spec=np.fft.rfft(noise);freq=np.fft.rfftfreq(len(t),1/SR)
    noise=np.fft.irfft(spec*((freq>800)&(freq<2800)),n=len(t))
    return (.3*noise+.8*np.sin(2*np.pi*280*pitch*t))*envelope(t,.005,.0007)

def sweep(d=.26,up=True):
    t=clock(d);u=t/d;freq=(420+1300*u**2) if up else (1450-1100*u**2)
    p=2*np.pi*np.cumsum(freq)/SR
    return (np.sin(p)+.28*np.sin(p*1.5)+.12*np.sin(p*2))*np.sin(np.pi*u)**1.6

def thud():
    t=clock(.14);p=2*np.pi*np.cumsum(100+160*np.exp(-t/.02))/SR
    return np.sin(p)*envelope(t,.036)

def build():
    music=np.zeros((N,2));effects=np.zeros((N,2))
    def add(buf,at,sig,gain=1,pan=0,echo=False):
        offset=round(at*SR)
        if offset<0 or offset>=N:return
        length=min(len(sig),N-offset);x=sig[:length]*gain
        angle=(pan+1)*math.pi/4
        buf[offset:offset+length,0]+=x*math.cos(angle)
        buf[offset:offset+length,1]+=x*math.sin(angle)
        if echo:
            add(buf,at+BEAT*.75,sig,gain*.15,-pan)
    # Dmaj9 / Bm9 / Gmaj9 / A6, 29 bars, with the final bar cut at the outro.
    chords=[([62,66,69,73,76],38),([59,62,66,69,73],35),([55,59,62,66,69],31),([57,61,64,66,71],33)]
    for bar in range(29):
        at=bar*4*BEAT;notes,root=chords[bar%4]
        # Syncopated mallet/synth pulse begins on frame zero and drives the opener.
        for step in [0,2,3,6,8,10,11,14]:
            when=at+step*BEAT/4
            if when>52.8:continue
            note=notes[(step//2+bar)%len(notes)]+12
            add(music,when,pluck(note),.17 if when<4.95 else .14,pan=(-.35 if step%4 else .35),echo=True)
        for step in [0,3,6,8,11,14]:
            when=at+step*BEAT/4
            if when>=4.95 and when<52.8:
                add(music,when,bass(root+(12 if step==11 else 0)),.30)
        for beat in [.75,2.5]:
            when=at+beat*BEAT
            if when>52.6:continue
            for j,note in enumerate(notes[1:]):
                add(music,when,rhodes(note),.055,pan=(j-1.5)*.16)
    # Drum phase is anchored to the spring latch, exactly 4.95s.
    k=0
    while 4.95+k*BEAT/4<52.90:
        at=4.95+k*BEAT/4
        add(music,at,hat(1 if k%4==0 else .55),.055,pan=.20 if k%2 else -.20)
        if k%4==0:add(music,at,kick(),.64)
        if k%8==4:add(music,at,rim(),.20,pan=-.08)
        if k%16==14:add(music,at,kick(),.25)
        k+=1
    # Pill glides, opaque UI wipes, and all return wipes use harmonic air only.
    starts=[3.2,7.6,14.1,18.3,22.5,28.2,33.2,37.4]
    for i,at in enumerate(starts):
        d=1.45 if i==7 else 1.25
        add(effects,at+.14,sweep(.26),.10,pan=-.15)
        add(effects,at+d-.15,sweep(.15,False),.08,pan=.2)
        add(effects,at+.40,pluck(86,.16),.055)
    for end in [3.2,7.6,14.1,18.3,22.5,28.2,33.2,37.4,50.2]:
        add(effects,end-.15,sweep(.15),.06,pan=-.15)
    for at in [.10,.24,.38,.52]:add(effects,at,key(1+(at%1)*.2),.34)
    add(effects,4.95,key(.85),.46);add(effects,4.972,key(1.25),.40)
    add(effects,4.95,pluck(78,.20),.13)
    # Continuous resonant fader glide follows the entire 1.65s left-to-right drag.
    add(effects,10.25,sweep(1.65),.035,pan=.3)
    for at in [15.85,19.9,24.65,31.15,39.95,41.5,43.75,47.0]:add(effects,at,key(),.20)
    add(effects,24.65,thud(),.30)
    for at in [26.15,42.70]:
        add(effects,at,key(1.2),.28)
        for j,n in enumerate([74,78,81]):add(effects,at+j*.045,pluck(n,.27),.14,pan=(j-1)*.16)
    for at in [31.15,31.57,31.99,32.41]:add(effects,at,rim(),.035)
    for j,at in enumerate([34.65,34.82,34.99,35.15]):add(effects,at,key(1+j*.07),.38)
    for n in [62,66,69,73,76]:add(music,38.85,rhodes(n,1.0),.065,echo=True)
    add(effects,50.65,sweep(.60,False),.17,pan=-.30)
    for n in [50,57,62,66,69,76]:add(music,51.30,rhodes(n,2.50),.12,echo=True)
    add(effects,51.30,pluck(86,1.25,0),.14)
    # Gentle bus saturation controls transients, then fixed headroom and gain.
    mixed=(music+effects)
    mixed=np.tanh(mixed*1.45)/1.45
    mixed*=10**(MASTER_DB/20)
    # Soft knee catches only isolated latch/kick coincidences, ceiling -1.94 dBFS.
    absolute=np.abs(mixed)
    mixed=np.sign(mixed)*np.where(absolute>.70,.70+.10*np.tanh((absolute-.70)/.10),absolute)
    # Short fade reaches mathematical zero exactly at 53.85s; retain 150ms PCM tail.
    fade=np.clip((53.85-np.arange(N)/SR)/.24,0,1)
    mixed*=fade[:,None]
    peak=float(np.abs(mixed).max())
    assert np.isfinite(mixed).all() and peak<.84, peak
    assert mixed.shape==(2592000,2)
    assert np.max(np.abs(mixed[round(4.95*SR):round(5.05*SR)]))>.1
    return mixed

def main():
    mix=build();path=Path(__file__).parent/'assets/audio/mix.wav';path.parent.mkdir(parents=True,exist_ok=True)
    with wave.open(str(path),'wb') as f:
        f.setnchannels(2);f.setsampwidth(2);f.setframerate(SR)
        f.writeframes((np.clip(mix,-1,1)*32767).astype('<i2').tobytes())
    print(f'{path.name}: {DURATION:.2f}s, {BPM} BPM, peak {20*np.log10(np.abs(mix).max()):.2f} dBFS')

if __name__=='__main__':main()
