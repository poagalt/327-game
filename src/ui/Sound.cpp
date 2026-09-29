#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ncurses.h>

#ifdef _WIN32
// b773: no fork() on Windows, so the Windows back end is a waveOut VOICE POOL instead of a
// child process per cue (see the "---- Windows" section below).
#include <windows.h>
#include <mmsystem.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#endif

#include "Sound.hpp"
#include "Platform.hpp"    // platformFileReadable -- the asset-directory probe
#include "GeneralUtil.hpp" // nowMs -- the per-effect rate limit below
#include "DebugLog.hpp"    // b782: a dropped/stolen cue is an event, not just an exit tally

// Asset basenames, indexed by SoundEffect. Files live in <sfxDir>/<name>.wav.
static const char* SFX_NAME[SFX_COUNT] = {
    "hit", "kill", "hurt", "pickup", "heal",
    "equip", "stairs", "ranged", "death", "win", "move", "clear", "dodge", "notice",
    "question", "sneak", "freeze", "lowhp", "dazzle", "dig",
    "charge", "shieldbreak", "swallow", "copower", "enchant",
    // b712 item cues (sfx/gen_sfx.py)
    "block", "parry", "zap", "horn", "net", "flame", "gold", "magic", "trip",
    // b779: the drink cue
    "potion"
};
// b712: adding an enum member without its basename here would read one past the array and play
// whatever followed it in memory. Nine new cues in one batch is exactly when that happens.
static_assert(sizeof(SFX_NAME) / sizeof(SFX_NAME[0]) == SFX_COUNT,
              "SFX_NAME must hold exactly one basename per SoundEffect");

// Batch 64 (owner: late floors "laggy... not smooth"): every playSound forks an aplay
// child. Holding a movement key fired a footstep fork per step, and a deep floor's 20+
// monsters each add their own hits/dodges/notices between the player's steps -- dozens of
// forks per second of scheduler churn for sounds that land on top of each other anyway.
// Rate limit per effect: a repeat of the SAME effect within SFX_MIN_GAP_MS is dropped
// (distinct effects still layer -- a kill still thuds over footsteps).
// b775 (owner: "sounds are occasionally partially or fully cut off ... usually right after
// another sound has fired ... probably now obsolete"): correct on Windows, so the gap is now
// PER BACK END. The 90 ms it was cost a real cue every time an effect legitimately repeated
// inside a tenth of a second -- a second hit landing in the same combat exchange, a second
// monster noticing you in the same monster phase -- and the player heard that as a sound
// swallowed right after the one before it. b773 kept the number on the theory that one effect
// could otherwise eat the whole voice pool; the pool is the thing to fix for that (it is
// bigger now and no longer chops a playing cue), not the ear. What is left on Windows is a
// same-frame de-duplicator: two copies of one clip started within a few ms do not sound twice
// as loud, they phase against each other and sound WRONG. Unix keeps the full 90: there the
// gap is holding back a fork-per-cue storm, which is a cost the voice pool does not have.
#ifdef _WIN32
#define SFX_MIN_GAP_MS 20
#else
#define SFX_MIN_GAP_MS 90
#endif
static long lastPlayedMs[SFX_COUNT] = { 0 };
// b775: nowMs() counts from process start, so it begins at ~0 -- and a zeroed lastPlayedMs
// then reads as "this effect played at time 0", muting every cue for the first SFX_MIN_GAP_MS
// of the run. Start the table BEFORE the clock instead.
static bool sfxGapPrimed = false;

static char sfxDir[512] = "";
static bool audioReady = false;
// b824 (owner round-80 #3): the MUFFLED set -- sfx/muffled/, derived from sfx/ by
// sfx/muffle_sfx.py (two poles of low-pass at 700 Hz, half the peak). muffledReady says the
// directory was found at init; g_muffled is the live state the game sets. Both back ends read
// the same two flags, so "which set is playing" is decided in exactly one place.
static bool muffledReady = false;
static bool g_muffled = false;
void soundSetMuffled(bool on) { g_muffled = on; }
// True only when there is genuinely a second set to reach for.
static bool useMuffled() { return g_muffled && muffledReady; }

// b774: what initSound decided, in one line, for the debug log. Audio fails OPEN by design --
// a box with no assets and no device still plays the game -- which means a silent run looks
// exactly like a working one, and b773 shipped with NOTHING anywhere saying which it was. The
// owner's first Windows run was silent and there was no way to tell why from inside the game.
// (Recorded rather than logged directly: initSound runs before debugInit has opened the file.)
// b791: sized to hold sfxDir (512) plus the longest surrounding text -- 256 truncated, and
// GCC's -Wformat-truncation said so on every build that could see sfxDir's array bound.
static char sfxStatus[640] = "sound: initSound not called";
const char* soundStatus() { return sfxStatus; }

// b775: the running tally, for the -d log's exit line. Both counters live in the Windows back
// end (the Unix path forks and cannot overflow a pool); on Unix this always reads zeroes.
static int sfxDroppedCount();
static int sfxStolenCount();
const char* soundWearLine() {
    static char buf[160];
    snprintf(buf, sizeof(buf),
             "sound wear: %d cue(s) dropped for a full pool, %d voice(s) stolen mid-clip"
             " (both should be 0 -- a nonzero steal means the pool is too small)",
             sfxDroppedCount(), sfxStolenCount());
    return buf;
}

// A directory is usable if it contains hit.wav (proxy for "assets present").
static bool dirHasAssets(const char* dir) {
    char path[600];
    snprintf(path, sizeof(path), "%s/hit.wav", dir);
    return platformFileReadable(path);
}

// Try the likely locations so the game works whether it's launched from the repo root,
// build/, or (on Windows) the unzipped folder the .exe sits in. Shared by both back ends;
// leaves sfxDir set and returns true if the assets were found.
//
// b774: the first two candidates are relative to the WORKING directory, and until now they
// were the only two -- so the assets were found only when the game was started from the repo
// root (or from build/). A shipped game.exe is double-clicked in Explorer, or run after a
// `cd build\win`, and in both cases the cwd is the .exe's own folder: "sfx" missed, "../sfx"
// resolved to build/sfx, and the whole sound system fell through to the terminal bell -- which
// on Windows is the system "ding" on EVERY footstep. The last three candidates anchor to the
// BINARY instead of the cwd, which no launch method can move: <exe>/sfx is the shipped layout
// (game.exe beside sfx/), and the two parents cover the in-tree build/win/game.exe.
static bool locateAssets() {
    char anchored[3][600];
    const char* exe = platformExeDir();
    snprintf(anchored[0], sizeof(anchored[0]), "%s/sfx", exe);
    snprintf(anchored[1], sizeof(anchored[1]), "%s/../sfx", exe);
    snprintf(anchored[2], sizeof(anchored[2]), "%s/../../sfx", exe);
    const char* candidates[] = { "sfx", "../sfx", anchored[0], anchored[1], anchored[2] };
    for(int i = 0; i < (int)(sizeof(candidates) / sizeof(candidates[0])); i++) {
        if(dirHasAssets(candidates[i])) {
            strncpy(sfxDir, candidates[i], sizeof(sfxDir) - 1);
            sfxDir[sizeof(sfxDir) - 1] = '\0';
            // b824: the muffled set sits INSIDE whichever directory won, so it needs no search
            // of its own and cannot resolve to a different install's assets. Optional by
            // design: an older sfx/ with no muffled/ plays exactly as it always did.
            char sub[600];
            snprintf(sub, sizeof(sub), "%s/muffled", sfxDir);
            muffledReady = dirHasAssets(sub);
            return true;
        }
    }
    return false;
}

// b824: the path of one cue in whichever set is currently speaking.
static void sfxPathFor(SoundEffect fx, char* out, size_t n, bool muffled) {
    if(muffled) { snprintf(out, n, "%s/muffled/%s.wav", sfxDir, SFX_NAME[fx]); }
    else        { snprintf(out, n, "%s/%s.wav", sfxDir, SFX_NAME[fx]); }
}

#ifdef _WIN32
// ---- Windows back end: a waveOut voice pool ------------------------------------------
//
// The Unix path forks a player process per cue, which is what lets a kill thud OVER a
// footstep. Windows has no fork, and the obvious substitute -- PlaySound(SND_ASYNC) -- plays
// exactly ONE sound at a time: each call cancels the one before it, so the busiest moments
// (the moment that most wants layering) would go nearly silent. So instead the assets are
// read into memory once at init and handed to a small pool of waveOut voices. Windows' audio
// engine mixes concurrent waveOut streams from one process, so this reproduces the Unix
// layering exactly, with no per-cue process and no disk read during play.
//
// SFX_VOICES is the cap on how many cues can sound at once.
//
// b775 (owner: "sounds are occasionally partially or fully cut off ... usually right after
// another sound has fired"). Two things in the b773 pool produced exactly that, and BOTH only
// bite once a second cue overlaps a first -- which is why the complaint names that moment:
//
//  1. VOICES WERE OPENED LAZILY. Only voice 0 was opened at init; voice N opened the first
//     time N cues overlapped. So the very first overlap ran waveOutOpen -- tens of ms of
//     device setup on the shared mixer -- WHILE the previous cue was rendering. The whole
//     pool is opened up front now (they are all one format; see the asset audit), so no cue
//     ever waits on a device open, and nothing is opened while audio is playing.
//  2. THE STEAL TOOK THE WRONG VOICE. Past the cap the OLDEST-STARTED voice was reset, and
//     "oldest" is not "nearest done": the six long assets ran 1.3-5.4 s (copower was 5.4)
//     against a 150-300 ms typical, so the cue most likely to be chopped mid-note was the
//     long ceremonial one that had only just begun. The pool is bigger, and a steal now takes
//     the voice with the LEAST TIME LEFT -- and refuses outright if even that one is still
//     mid-clip, dropping the newcomer instead. A cue that never starts is a smaller lie than
//     a cue cut in half.
//
// b782 (owner: "sound effect cutoff appears to be back ... audio seems to be cut entirely off
// certain keypresses until a specific keypress is pressed then it comes back"). Two hardenings,
// because the pool's own bookkeeping cannot deadlock (reapVoices frees on WHDR_DONE every call):
//  - 24 voices, up from 16. 16 was sized to a descent monster phase; the ascent scales BODIES
//    with artifacts held, and a crowded phase that overflows the pool DROPS the player's own
//    action cue -- which is heard as "my keypress made no sound".
//  - THE KEEP-ALIVE VOICE below: many Windows output paths (Bluetooth A2DP sleep, HDMI receivers,
//    "audio enhancement" power saving) mute the first fraction of a second after real silence,
//    which eats a 150 ms footstep WHOLE -- silence until some longer cue re-wakes the sink, i.e.
//    exactly "cut off until a specific keypress brings it back". An inaudible looping silent
//    buffer keeps the shared mixer rendering so the sink never sleeps between cues.
// Both counters below now also log a -d event line AT THE MOMENT of a drop/steal, so the next
// debug run says which cue died and when instead of one tally at exit.
#define SFX_VOICES 24

struct Clip {
    unsigned char* data;   // raw PCM frames (NOT the RIFF header)
    unsigned long  bytes;
    WAVEFORMATEX   fmt;
    bool           ok;
    long           ms;     // b775: playing length, so a steal can pick what is nearest done
};
static Clip clips[SFX_COUNT];
// b824: the muffled twin of every clip, loaded at init from sfx/muffled/. Kept resident rather
// than filtered on demand -- the pool must not do DSP on the hot path, and 2.3 MB of PCM is
// nothing beside a device open. A clip whose twin failed to load simply plays unmuffled.
static Clip clipsMuf[SFX_COUNT];

struct Voice {
    HWAVEOUT     hwo;
    WAVEHDR      hdr;
    WAVEFORMATEX fmt;      // what hwo is currently OPEN as
    bool         open;
    bool         busy;     // a buffer has been written and not yet reclaimed
    long         startedMs;
    long         endsAtMs; // b775: startedMs + the clip's own length
};
static Voice voices[SFX_VOICES];
// b775: counters for the -d log, so "a sound got cut off" is answerable from a run instead of
// from memory. Both should be 0 in normal play; a nonzero steal count is the pool overflowing.
static int sfxDropped = 0, sfxStolen = 0;

// b782: the keep-alive voice -- one extra waveOut stream looping a half second of silence
// forever, OUTSIDE the pool, so the output sink never hears "no audio" and never power-saves.
// Best-effort: if it cannot open, the game plays exactly as before.
static HWAVEOUT      kaHwo;
static WAVEHDR       kaHdr;
static unsigned char* kaBuf = NULL;
static bool          kaOn = false;

// Read one 16/8-bit PCM .wav into `c`. Walks the RIFF chunk list rather than assuming the
// canonical 44-byte header: a .wav written by any tool other than gen_sfx.py can carry
// LIST/fact chunks ahead of the data, and trusting the 44 would play those chunks as if they
// were audio.
static bool loadClip(const char* path, Clip* c) {
    FILE* f = fopen(path, "rb");
    if(!f) return false;
    char riff[12];
    if(fread(riff, 1, 12, f) != 12 || memcmp(riff, "RIFF", 4) || memcmp(riff + 8, "WAVE", 4)) {
        fclose(f); return false;
    }
    bool haveFmt = false;
    while(true) {
        char id[4];
        unsigned int sz;
        if(fread(id, 1, 4, f) != 4) break;
        if(fread(&sz, 4, 1, f) != 1) break;
        if(!memcmp(id, "fmt ", 4)) {
            // Read the 16 canonical fmt bytes FIELD BY FIELD rather than into a
            // PCMWAVEFORMAT. That struct is 4-byte aligned, so its wBitsPerSample sits at
            // offset 16 while the chunk puts the bit depth at 14 -- a struct-sized read
            // leaves the depth UNSET, and a zero there makes waveOutOpen reject every cue.
            // Scalars are the only layout-proof way to walk a file format.
            if(sz < 16) break;
            unsigned short fmtTag = 0, chans = 0, blockAlign = 0, bits = 0;
            unsigned int rate = 0, avgBps = 0;
            if(fread(&fmtTag, 2, 1, f) != 1) break;
            if(fread(&chans,  2, 1, f) != 1) break;
            if(fread(&rate,   4, 1, f) != 1) break;
            if(fread(&avgBps, 4, 1, f) != 1) break;
            if(fread(&blockAlign, 2, 1, f) != 1) break;
            if(fread(&bits,   2, 1, f) != 1) break;
            if(sz > 16) fseek(f, (long) (sz - 16), SEEK_CUR); // WAVE_FORMAT_EXTENSIBLE tail
            if(fmtTag != WAVE_FORMAT_PCM) break;              // no decoder here: PCM only
            if(chans == 0 || rate == 0 || (bits != 8 && bits != 16)) break; // waveOut's range
            memset(&c->fmt, 0, sizeof(c->fmt));
            c->fmt.wFormatTag      = WAVE_FORMAT_PCM;
            c->fmt.nChannels       = chans;
            c->fmt.nSamplesPerSec  = rate;
            c->fmt.nBlockAlign     = blockAlign ? blockAlign : (WORD) (chans * (bits / 8));
            c->fmt.nAvgBytesPerSec = avgBps ? avgBps : rate * c->fmt.nBlockAlign;
            c->fmt.wBitsPerSample  = bits;
            c->fmt.cbSize          = 0;
            haveFmt = true;
        } else if(!memcmp(id, "data", 4)) {
            if(!haveFmt) break;               // data before fmt: malformed, give up
            c->data = (unsigned char*) malloc(sz);
            if(!c->data) break;
            if(fread(c->data, 1, sz, f) != sz) { free(c->data); c->data = NULL; break; }
            c->bytes = sz;
            // b775: how long this clip actually plays for, from the format's own byte rate.
            c->ms = c->fmt.nAvgBytesPerSec
                        ? (long) ((double) sz * 1000.0 / (double) c->fmt.nAvgBytesPerSec) : 0;
            c->ok = true;
            break;                            // one data chunk is all the game's assets carry
        } else {
            fseek(f, (long) (sz + (sz & 1)), SEEK_CUR); // RIFF chunks are word-aligned
        }
    }
    fclose(f);
    return c->ok;
}

// Reclaim any voice whose buffer the driver has finished with.
static void reapVoices() {
    for(int i = 0; i < SFX_VOICES; i++) {
        if(voices[i].busy && (voices[i].hdr.dwFlags & WHDR_DONE)) {
            waveOutUnprepareHeader(voices[i].hwo, &voices[i].hdr, sizeof(WAVEHDR));
            voices[i].busy = false;
        }
    }
}

static void shutdownSoundWin() {
    if(kaOn) {
        waveOutReset(kaHwo); // a reset also breaks the infinite loop
        waveOutUnprepareHeader(kaHwo, &kaHdr, sizeof(WAVEHDR));
        waveOutClose(kaHwo);
        free(kaBuf);
        kaBuf = NULL;
        kaOn = false;
    }
    for(int i = 0; i < SFX_VOICES; i++) {
        if(!voices[i].open) continue;
        waveOutReset(voices[i].hwo); // stop mid-buffer rather than block on the close
        if(voices[i].busy) waveOutUnprepareHeader(voices[i].hwo, &voices[i].hdr, sizeof(WAVEHDR));
        waveOutClose(voices[i].hwo);
        voices[i].open = voices[i].busy = false;
    }
}

// b782: start the keep-alive stream (see the SFX_VOICES comment). A looping buffer needs no
// per-frame maintenance -- WHDR_BEGINLOOP/ENDLOOP with infinite dwLoops replays the same half
// second of silence until reset -- so this costs nothing on any hot path.
static void startKeepAlive(const WAVEFORMATEX& fmt) {
    if(waveOutOpen(&kaHwo, WAVE_MAPPER, (WAVEFORMATEX*) &fmt, 0, 0, CALLBACK_NULL)
       != MMSYSERR_NOERROR)
        return;
    unsigned long bytes = fmt.nAvgBytesPerSec / 2; // half a second per lap
    kaBuf = (unsigned char*) malloc(bytes);
    if(!kaBuf) { waveOutClose(kaHwo); return; }
    // Digital silence is 0 for 16-bit PCM but the MIDPOINT (0x80) for unsigned 8-bit.
    memset(kaBuf, fmt.wBitsPerSample == 8 ? 0x80 : 0x00, bytes);
    memset(&kaHdr, 0, sizeof(kaHdr));
    kaHdr.lpData         = (LPSTR) kaBuf;
    kaHdr.dwBufferLength = bytes;
    if(waveOutPrepareHeader(kaHwo, &kaHdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
        waveOutClose(kaHwo); free(kaBuf); kaBuf = NULL;
        return;
    }
    kaHdr.dwLoops  = 0xFFFFFFFF; // loop until shutdown
    kaHdr.dwFlags |= WHDR_BEGINLOOP | WHDR_ENDLOOP;
    if(waveOutWrite(kaHwo, &kaHdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
        waveOutUnprepareHeader(kaHwo, &kaHdr, sizeof(WAVEHDR));
        waveOutClose(kaHwo); free(kaBuf); kaBuf = NULL;
        return;
    }
    kaOn = true;
}

static bool sameFormat(const WAVEFORMATEX& a, const WAVEFORMATEX& b) {
    return a.nChannels == b.nChannels && a.nSamplesPerSec == b.nSamplesPerSec
        && a.wBitsPerSample == b.wBitsPerSample;
}

static void initSoundWin() {
    if(!locateAssets()) {
        snprintf(sfxStatus, sizeof(sfxStatus),
                 "sound: NO ASSETS -- no sfx/hit.wav under the cwd or beside the .exe (%s)"
                 " -> terminal bell", platformExeDir());
        return;
    }
    // Load every asset up front. A missing or non-PCM file just leaves that cue silent
    // (clip.ok false) instead of failing the whole audio system -- the same tolerance the
    // Unix path has, where a missing .wav simply makes aplay exit nonzero in the child.
    int loaded = 0, loadedMuf = 0;
    char path[600];
    for(int i = 0; i < SFX_COUNT; i++) {
        memset(&clips[i], 0, sizeof(clips[i]));
        sfxPathFor((SoundEffect) i, path, sizeof(path), false);
        if(loadClip(path, &clips[i])) loaded++;
        memset(&clipsMuf[i], 0, sizeof(clipsMuf[i]));
        if(muffledReady) {
            sfxPathFor((SoundEffect) i, path, sizeof(path), true);
            if(loadClip(path, &clipsMuf[i])) loadedMuf++;
        }
    }
    if(muffledReady && loadedMuf == 0) { muffledReady = false; } // nothing usable there
    if(loaded == 0) {
        snprintf(sfxStatus, sizeof(sfxStatus),
                 "sound: %s found but 0/%d clips parsed (non-PCM or truncated?) -> terminal bell",
                 sfxDir, SFX_COUNT);
        return; // nothing playable -> beep() fallback
    }
    // Prove a voice can actually open before claiming audio works: a box with no output
    // device must fall through to beep(), not sit here silently dropping every cue.
    WAVEFORMATEX probe;
    for(int i = 0; i < SFX_COUNT; i++) {
        if(clips[i].ok) { probe = clips[i].fmt; break; }
    }
    // b775: open the WHOLE pool here, not one voice. b773 opened voice 0 and let the rest open
    // on demand, which put a device open -- tens of milliseconds of shared-mixer setup -- in
    // the middle of the first cue that overlapped another one. That is precisely the moment
    // the owner reports a sound breaking up. Opening N idle streams costs nothing to keep, and
    // every asset is the same format (audited: 34/34 are 1ch/48000/16), so one open per voice
    // is all any of them will ever need. A box that will only give us some of them still
    // works, just with a smaller pool; only ZERO is a real failure.
    int opened = 0;
    for(int i = 0; i < SFX_VOICES; i++) {
        if(waveOutOpen(&voices[i].hwo, WAVE_MAPPER, &probe, 0, 0, CALLBACK_NULL)
           != MMSYSERR_NOERROR)
            break;
        voices[i].fmt = probe;
        voices[i].open = true;
        opened++;
    }
    if(opened == 0) {
        snprintf(sfxStatus, sizeof(sfxStatus),
                 "sound: %d/%d clips loaded from %s but waveOutOpen failed (%u output"
                 " device(s)) -> terminal bell",
                 loaded, SFX_COUNT, sfxDir, (unsigned) waveOutGetNumDevs());
        return;
    }
    atexit(shutdownSoundWin);
    startKeepAlive(probe); // b782: hold the output sink awake between cues
    audioReady = true;
    snprintf(sfxStatus, sizeof(sfxStatus),
             "sound: waveOut pool ready, %d/%d voices, %d/%d clips from %s, keep-alive %s,"
             " muffled set %s (%d/%d)",
             opened, SFX_VOICES, loaded, SFX_COUNT, sfxDir, kaOn ? "on" : "OFF",
             muffledReady ? "on" : "ABSENT", loadedMuf, SFX_COUNT);
}

static void playSoundWin(SoundEffect fx) {
    // b824: one lookup decides which set speaks; everything below is untouched. The muffled
    // twin carries the same format as its source (muffle_sfx.py preserves rate/width/channels
    // deliberately), so it never takes the voice-retune fallback further down.
    const Clip& c = (useMuffled() && clipsMuf[fx].ok) ? clipsMuf[fx] : clips[fx];
    if(!c.ok) return;
    long now = nowMs();
    reapVoices();
    // Pick a voice. A free one first -- and after b775 opened the whole pool at init, "free"
    // also means "already open", so the common path touches no device call but the write.
    int pick = -1;
    for(int i = 0; i < SFX_VOICES && pick < 0; i++) {
        if(voices[i].open && !voices[i].busy) pick = i;
    }
    if(pick < 0) {
        // Every voice is mid-clip. b773 reset the one that STARTED FIRST, which is the wrong
        // question: with assets running from 150 ms to 5.4 s, the earliest-started cue is
        // routinely the one with the most left to play, so the pool chopped the long
        // ceremonial sounds in half by preference. Take the one NEAREST DONE instead...
        long bestLeft = 0;
        for(int i = 0; i < SFX_VOICES; i++) {
            if(!voices[i].open) continue;
            long left = voices[i].endsAtMs - now;
            if(pick < 0 || left < bestLeft) { pick = i; bestLeft = left; }
        }
        // ...and if even that one is still genuinely sounding, do not cut it: let the new cue
        // go. A sound the player never hears is a smaller lie than a sound that stops halfway,
        // and at sixteen voices this is already the far edge of what a monster phase produces.
        if(pick < 0 || bestLeft > 0) {
            sfxDropped++;
            debugLogEvent("SFX dropped: %s (pool of %d full, nearest voice %ld ms from done)",
                          SFX_NAME[fx], SFX_VOICES, bestLeft);
            return;
        }
        waveOutReset(voices[pick].hwo); // marks the stolen buffer done
        waveOutUnprepareHeader(voices[pick].hwo, &voices[pick].hdr, sizeof(WAVEHDR));
        voices[pick].busy = false;
        sfxStolen++;
        debugLogEvent("SFX stole a voice for: %s", SFX_NAME[fx]);
    }
    Voice& v = voices[pick];
    // The pool is opened once, at init, in the assets' single shared format (34/34 are
    // 1ch/48000/16). A clip that somehow arrives in another format retunes its voice rather
    // than being played at the wrong rate -- but nothing in sfx/ takes this path today, and
    // b775 wants no device call on the hot path, so it stays a fallback and not the norm.
    if(v.open && !sameFormat(v.fmt, c.fmt)) {
        waveOutClose(v.hwo);
        v.open = false;
    }
    if(!v.open) {
        if(waveOutOpen(&v.hwo, WAVE_MAPPER, &c.fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            return; // device busy/gone: drop this cue, keep the rest of the pool alive
        v.fmt = c.fmt;
        v.open = true;
    }
    memset(&v.hdr, 0, sizeof(v.hdr));
    v.hdr.lpData         = (LPSTR) c.data;
    v.hdr.dwBufferLength = c.bytes;
    if(waveOutPrepareHeader(v.hwo, &v.hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) return;
    if(waveOutWrite(v.hwo, &v.hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
        waveOutUnprepareHeader(v.hwo, &v.hdr, sizeof(WAVEHDR));
        return;
    }
    v.busy = true;
    v.startedMs = now;
    v.endsAtMs  = now + c.ms;
}

#else
// ---- Unix back end: one player process per cue ----------------------------------------

// The chosen player, decided once at init (see detectPlayer). aplay is preferred: the assets are
// now generated at the device's native 48000 Hz (sfx/gen_sfx.py), so NO player resamples them.
// That's the key -- b91 switched to pw-play to cure the aplay tail-cutoff, but pw-play's resampler
// chewing on 22050->48000 naive square/saw waves read as "crunchy". Native-rate assets remove the
// resample entirely, and a 120ms trailing silence pad on every clip means aplay's early drain only
// ever loses silence, never the real tail. So aplay gives the cleanest timbre with no cutoff;
// pw-play (native pipewire) and paplay (pulse) stay as fallbacks for boxes without aplay.
static const char* sfxPlayer = NULL;     // e.g. "aplay"
static const char* sfxPlayerArg = NULL;  // a single fixed arg (aplay's "-q"), or NULL

static bool binExists(const char* name) {
    char path[600];
    const char* dirs[] = { "/usr/bin", "/bin", "/usr/local/bin" };
    for(int i = 0; i < (int)(sizeof(dirs) / sizeof(dirs[0])); i++) {
        snprintf(path, sizeof(path), "%s/%s", dirs[i], name);
        if(access(path, X_OK) == 0) return true;
    }
    return false;
}

// Pick the best available player: aplay (cleanest, no resample of the native-rate assets), then
// native pipewire, then pulse. Returns false (no player -> beep fallback) if none is present.
static bool detectPlayer() {
    if(binExists("aplay"))   { sfxPlayer = "aplay";   sfxPlayerArg = "-q"; return true; }
    if(binExists("pw-play")) { sfxPlayer = "pw-play"; sfxPlayerArg = NULL; return true; }
    if(binExists("paplay"))  { sfxPlayer = "paplay";  sfxPlayerArg = NULL; return true; }
    return false;
}

static void initSoundUnix() {
    if(!detectPlayer()) {
        snprintf(sfxStatus, sizeof(sfxStatus),
                 "sound: no aplay/pw-play/paplay on PATH -> terminal bell");
        return; // no player -> beep() fallback
    }
    if(!locateAssets()) {
        snprintf(sfxStatus, sizeof(sfxStatus),
                 "sound: %s found but no sfx/hit.wav under the cwd or beside the binary (%s)"
                 " -> terminal bell", sfxPlayer, platformExeDir());
        return;
    }
    audioReady = true;
    snprintf(sfxStatus, sizeof(sfxStatus), "sound: %s ready, assets in %s, muffled set %s",
             sfxPlayer, sfxDir, muffledReady ? "on" : "ABSENT"); // b824
    // Auto-reap the aplay children so they don't become zombies.
    signal(SIGCHLD, SIG_IGN);
}

static void playSoundUnix(SoundEffect fx) {
    char path[600];
    sfxPathFor(fx, path, sizeof(path), useMuffled()); // b824: the whole muffle, on this back end

    pid_t pid = fork();
    if(pid == 0) { // child: silence I/O and hand off to the detected player
        int devnull = open("/dev/null", O_RDWR);
        if(devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
        }
        if(sfxPlayerArg)
            execlp(sfxPlayer, sfxPlayer, sfxPlayerArg, path, (char*) NULL);
        else
            execlp(sfxPlayer, sfxPlayer, path, (char*) NULL);
        _exit(127); // exec failed
    }
    // parent: return immediately; the child plays asynchronously
}
#endif

// ---- the shared face ------------------------------------------------------------------

#ifdef _WIN32
static int sfxDroppedCount() { return sfxDropped; }
static int sfxStolenCount()  { return sfxStolen; }
#else
static int sfxDroppedCount() { return 0; } // the fork path has no pool to overflow
static int sfxStolenCount()  { return 0; }
#endif

void initSound() {
    audioReady = false;
#ifdef _WIN32
    initSoundWin();
#else
    initSoundUnix();
#endif
    // b775: prime the per-effect gap table to "one full gap ago" rather than leaving it at
    // zero. nowMs() counts from process start, so a zeroed entry means "played at t=0", and
    // every cue in the run's first SFX_MIN_GAP_MS was being swallowed by the repeat filter --
    // including the arrival sound on floor 1.
    for(int i = 0; i < SFX_COUNT; i++) { lastPlayedMs[i] = -(long) SFX_MIN_GAP_MS; }
    sfxGapPrimed = true;
}

void playSound(SoundEffect fx) {
    if(fx < 0 || fx >= SFX_COUNT) {
        return;
    }
    long t = nowMs();
    if(sfxGapPrimed && t - lastPlayedMs[fx] < SFX_MIN_GAP_MS)
        return; // the same clip started a moment ago: a second copy phases against it
    lastPlayedMs[fx] = t;
    if(!audioReady) {
        beep(); // terminal-bell fallback
        return;
    }
#ifdef _WIN32
    playSoundWin(fx);
#else
    playSoundUnix(fx);
#endif
}
