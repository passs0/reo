#include "../../../vblank_music_diag.h"
#include "CriAudio.h"
#include "ReoSoundBanks.h"
#include "ps2_host_backend.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <unordered_map>

// Private diagnostic bridge; no runtime header or public layout changes.
namespace ps2_reo_sound { void reportAudioPaths(); }

float reoAudioMasterGain();
void reoAudioResetStreams();
void reoAudioPoll();
float reoAudioStreamGain(uint32_t handle);

namespace ps2_cri_audio {
namespace {
constexpr uint32_t outputRate=48000;
struct Channel { std::deque<int16_t> pcm; uint64_t queued=0, consumed=0, producerNs=0; uint32_t producerReports=0; };
struct Voice {
    uint32_t left=0,right=0,channels=0,frequency=48000,volume=256;
    float mixerGain=1;
    bool playing=false,draining=false; double phase=0; // draining: stopped by the game, plays out accepted PCM
    uint64_t lateSamples=0, skippedSamples=0, startNs=0, firstNs=0, startByte=0;
    bool firstReported=false;
    uint64_t pathActive=0,pathValid=0,pathSignal=0,pathSkipped=0;
    uint64_t reportedActive=0,reportedValid=0,reportedSignal=0,reportedSkipped=0;
};
std::mutex mutex;
std::unordered_map<uint32_t,Channel> channels;
std::unordered_map<uint32_t,Voice> voices;
AudioStream stream{};
bool ready=false;
bool externalClock=false;
uint64_t outputFrames=0, signalFrames=0, underrunFrames=0;
auto lastTick=std::chrono::steady_clock::now();
auto lastReport=lastTick;
uint64_t lastFrames=0,lastSignal=0,lastUnderrun=0;
const bool syncLog=std::getenv("REO_CRI_SYNC_LOG")!=nullptr;
const bool pathLog=std::getenv("REO_AUDIO_PATH_LOG")!=nullptr;
const auto pathEpoch=std::chrono::steady_clock::now();
const double pathAfterSeconds=[] {
    const char* value=std::getenv("REO_AUDIO_PATH_AT");
    return value ? std::max(0.0,std::atof(value)) : 0.0;
}();
uint32_t pathReports=0;
uint64_t clockNs() { return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

// Called by raylib's audio thread. Its sample requests provide the playback clock.
void renderLocked(float* dst, unsigned frames) {
    if (dst) std::fill(dst,dst+frames*2,0.0f);
    for(auto& entry:voices) entry.second.mixerGain=reoAudioStreamGain(entry.first);
    for (unsigned i=0;i<frames;++i) {
        float l=0,r=0; bool starved=false;
        for (auto& entry:voices) {
            Voice& v=entry.second;
            if (!v.playing || !v.left || !v.channels) continue;
            if (pathLog) ++v.pathActive;
            auto li=channels.find(v.left), ri=channels.find(v.right);
            // Silence still occupies device time. If the producer misses a
            // deadline, discard that interval when its PCM arrives instead of
            // permanently moving this voice behind the picture. Skip stereo
            // pairs together and count real bytes so SJX replies remain valid.
            while (v.lateSamples && li!=channels.end() && !li->second.pcm.empty() &&
                (v.channels==1 || (ri!=channels.end() && !ri->second.pcm.empty()))) {
                li->second.pcm.pop_front();li->second.consumed+=2;
                if(v.channels>1){ri->second.pcm.pop_front();ri->second.consumed+=2;}
                --v.lateSamples;++v.skippedSamples;
                if (pathLog) ++v.pathSkipped;
            }
            if (v.draining && (li==channels.end() || li->second.pcm.empty() ||
                (v.channels>1 && (ri==channels.end() || ri->second.pcm.empty())))) {
                v.draining=false;v.playing=false;v.lateSamples=0;v.phase=0;continue; // drained: really stop
            }
            if (li==channels.end() || li->second.pcm.empty() ||
                (v.channels>1 && (ri==channels.end() || ri->second.pcm.empty()))) {
                starved=true;v.phase+=v.frequency/static_cast<double>(outputRate);
                const auto missed=static_cast<uint64_t>(v.phase);v.lateSamples+=missed;v.phase-=missed;continue;
            }
            if (syncLog && !v.firstNs) v.firstNs=clockNs();
            if (pathLog) {
                ++v.pathValid;
                v.pathSignal += v.volume != 0 && (li->second.pcm.front() != 0 ||
                    (v.channels > 1 && ri->second.pcm.front() != 0));
            }
            const float gain=std::min(v.volume,256u)/256.0f/32768.0f*v.mixerGain;
            l+=li->second.pcm.front()*gain;
            r+=(v.channels>1?ri->second.pcm.front():li->second.pcm.front())*gain;
            v.phase+=v.frequency/static_cast<double>(outputRate);
            while (v.phase>=1.0) {
                if (li->second.pcm.empty() || (v.channels>1 && ri->second.pcm.empty())) break;
                li->second.pcm.pop_front(); li->second.consumed+=2;
                if (v.channels>1) { ri->second.pcm.pop_front();ri->second.consumed+=2; }
                v.phase-=1.0;
            }
        }
        if (dst) { dst[i*2]=std::clamp(l,-1.0f,1.0f); dst[i*2+1]=std::clamp(r,-1.0f,1.0f); }
        ++outputFrames;
        signalFrames+=(l!=0 || r!=0);
        underrunFrames+=starved;
    }
}
void callback(void* buffer, unsigned frames) { render(static_cast<float*>(buffer),frames); }
void ensureOutput() {
    if (ready || !IsAudioDeviceReady()) return;
    // Callback streams bypass the source ring; device buffering sets latency.
    SetAudioStreamBufferSizeDefault(512);
    stream=LoadAudioStream(outputRate,32,2);
    if (!IsAudioStreamValid(stream)) return;
    SetAudioStreamCallback(stream,callback);
    ready=true;
    PlayAudioStream(stream);
    std::fprintf(stderr,"[CRI-AUDIO] output ready: signed PCM16 -> stereo float32, 48000 Hz\n");
}
void tickLocked() {
    reoAudioPoll();
    const auto now=std::chrono::steady_clock::now();
    if (syncLog) for (auto& entry:voices) {
        auto& v=entry.second;
        if (v.firstNs && !v.firstReported) {
            std::fprintf(stderr,"[CRI-SYNC] first voice=%x ns=%llu startDelayMs=%.3f startByte=%llu\n",entry.first,
                static_cast<unsigned long long>(v.firstNs),(v.firstNs-v.startNs)/1000000.0,
                static_cast<unsigned long long>(v.startByte));
            v.firstReported=true;
        }
    }
    if (!ready && !externalClock) {
        // Deterministic wall-clock progress for headless tests; retains PCM rate,
        // stereo pairing and fractional frames rather than assuming ADX bytes.
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(now-lastTick).count();
        const uint64_t n=std::min<uint64_t>(outputRate/4,static_cast<uint64_t>(std::max<int64_t>(0,ns))*outputRate/1000000000ull);
        if (n) { renderLocked(nullptr,static_cast<unsigned>(n));lastTick+=std::chrono::nanoseconds(n*1000000000ull/outputRate); }
    }
    if (now-lastReport>=std::chrono::seconds(1)) {
        size_t queued=0;for(const auto& c:channels) queued+=c.second.pcm.size();
        std::fprintf(stderr,"[CRI-AUDIO] frames=%llu signal=%llu underrun=%llu queuedSamples=%zu host=%d\n",
          static_cast<unsigned long long>(outputFrames-lastFrames),static_cast<unsigned long long>(signalFrames-lastSignal),
          static_cast<unsigned long long>(underrunFrames-lastUnderrun),queued,ready?1:0);
        ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::AudioReport,outputFrames,signalFrames,underrunFrames);
        lastReport=now;lastFrames=outputFrames;lastSignal=signalFrames;lastUnderrun=underrunFrames;
        // This existing guest-side report path is never entered by the device
        // callback. Per-voice counters distinguish missing PCM from valid silence.
        if (pathLog && pathReports < 96u && std::chrono::duration<double>(now-pathEpoch).count() >= pathAfterSeconds) {
            ++pathReports;
            const uint64_t ns = clockNs();
            unsigned rows=0,omitted=0;
            for (auto& entry : voices) {
                auto& v = entry.second;
                const uint64_t active = v.pathActive - v.reportedActive;
                const uint64_t valid = v.pathValid - v.reportedValid;
                const uint64_t signal = v.pathSignal - v.reportedSignal;
                const uint64_t skipped = v.pathSkipped - v.reportedSkipped;
                v.reportedActive=v.pathActive;v.reportedValid=v.pathValid;
                v.reportedSignal=v.pathSignal;v.reportedSkipped=v.pathSkipped;
                if (!active && !skipped) continue;
                if (rows++ >= 16u) { ++omitted;continue; }
                const auto left = channels.find(v.left), right = channels.find(v.right);
                std::fprintf(stderr,"[AUDIO-PATH] cri voice=%x left=%x right=%x frequency=%u channels=%u playing=%u activeFrames=%llu validFrames=%llu silentFrames=%llu starvedFrames=%llu signalFrames=%llu skippedSamples=%llu queuedLeft=%zu queuedRight=%zu ns=%llu\n",
                    entry.first,v.left,v.right,v.frequency,v.channels,v.playing?1u:0u,
                    static_cast<unsigned long long>(active),static_cast<unsigned long long>(valid),
                    static_cast<unsigned long long>(valid-signal),static_cast<unsigned long long>(active-valid),
                    static_cast<unsigned long long>(signal),static_cast<unsigned long long>(skipped),
                    left==channels.end()?0:left->second.pcm.size(),right==channels.end()?0:right->second.pcm.size(),
                    static_cast<unsigned long long>(ns));
            }
            if (omitted) std::fprintf(stderr,"[AUDIO-PATH] cri omittedRows=%u ns=%llu\n",omitted,static_cast<unsigned long long>(ns));
            ps2_reo_sound::reportAudioPaths();
        }
        if (syncLog) for (const auto& entry:voices) {
            const auto& v=entry.second;if(!v.playing) continue;
            const auto c=channels.find(v.left);
            std::fprintf(stderr,"[CRI-SYNC] position voice=%x ns=%llu pcmSeconds=%.6f elapsed=%.6f skipped=%llu late=%llu\n",entry.first,
                static_cast<unsigned long long>(clockNs()),c==channels.end()?0.0:(c->second.consumed-v.startByte)/(2.0*v.frequency),
                (clockNs()-v.startNs)/1000000000.0,static_cast<unsigned long long>(v.skippedSamples),static_cast<unsigned long long>(v.lateSamples));
        }
    }
}
}
void ensureHostOutput() { reoAudioPoll();ensureOutput(); }
void render(float* dst,unsigned frames) {
    {
        std::lock_guard<std::mutex> lock(mutex);
        externalClock=true;
        renderLocked(dst,frames);
    }
    // Keep the independent bank lock outside the CRI queue lock. Stream pause or
    // reset must not erase separately playing menu/character voices.
    ps2_reo_sound::mix(dst,frames);
    const float master=reoAudioMasterGain();
    if (dst) for (unsigned i=0;i<frames*2;++i) dst[i]=std::clamp(dst[i]*master,-1.0f,1.0f);
}
bool queue(uint32_t key,const uint8_t* bytes,uint32_t length,uint64_t& endByte) {
    if (!key || !bytes || !length || (length&1) || length>0x4000) return false;
    ensureOutput();
    std::unique_lock<std::mutex> lock(mutex);tickLocked();
    auto& c=channels[key];
    if(c.pcm.size()+length/2>outputRate*2) return false;
    for(uint32_t i=0;i<length;i+=2) { int16_t x;std::memcpy(&x,bytes+i,2);c.pcm.push_back(x); }
    // Diagnostic capture runs on the guest producer, never the audio callback.
    // Bounded to eight seconds per channel; files stay in the smoke directory.
    if (std::getenv("REO_CRI_PCM_DUMP") && c.queued < outputRate*2u*8u) {
        char name[64];std::snprintf(name,sizeof(name),"cri-pcm-%08x.raw",key);
        if (FILE* f=std::fopen(name,c.queued?"ab":"wb")) {
            std::fwrite(bytes,1,std::min<uint64_t>(length,outputRate*2u*8u-c.queued),f);
            std::fclose(f);
        }
    }
    c.queued+=length;endByte=c.queued;
    ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::PcmPush,key,length,c.queued,c.consumed,c.pcm.size(),outputFrames);
    static const bool producerLog = std::getenv("REO_CRI_PRODUCER_LOG") != nullptr;
    if (producerLog) {
        const uint64_t now = clockNs();
        const uint64_t gapUs = c.producerNs ? (now - c.producerNs) / 1000u : 0;
        c.producerNs = now;
        if (c.producerReports < 64u && (c.producerReports < 3u || gapUs >= 40000u)) {
            ++c.producerReports;
            const size_t available = c.pcm.size();
            const uint64_t consumedByte = c.consumed;
            lock.unlock(); // Never hold the audio queue mutex while writing this diagnostic.
            std::fprintf(stderr, "[CRI-PRODUCER] key=%x bytes=%u queuedSamples=%zu consumedByte=%llu endByte=%llu gapUs=%llu ns=%llu\n",
                key, length, available, static_cast<unsigned long long>(consumedByte),
                static_cast<unsigned long long>(endByte), static_cast<unsigned long long>(gapUs),
                static_cast<unsigned long long>(now));
        }
    }
    return true;
}
void configure(uint32_t voice,uint32_t left,uint32_t right,uint32_t nch,uint32_t freq,uint32_t vol,bool playing) {
    ensureOutput();std::lock_guard<std::mutex> lock(mutex);tickLocked();
    auto& v=voices[voice];
    if (playing) v.draining=false;
    else if (v.draining) playing=true; // drain() requested: keep playing until the queue empties
    v.left=left;v.right=right;v.channels=std::min(nch,2u);
    v.frequency=std::clamp(freq?freq:48000u,8000u,96000u);v.volume=vol;
    if (playing!=v.playing) { v.lateSamples=0;v.skippedSamples=0; }
    if (playing && !v.playing) {
        for (const uint32_t key : {left, right}) {
            const auto channel = channels.find(key);
            if (channel != channels.end()) {
                channel->second.producerNs = 0;
                channel->second.producerReports = 0;
            }
        }
    }
    if (syncLog && playing!=v.playing) {
        v.startNs=clockNs();v.firstNs=0;v.firstReported=false;
        const auto c=channels.find(left);v.startByte=c==channels.end()?0:c->second.consumed;
        const auto rightChannel = channels.find(right);
        std::fprintf(stderr,"[CRI-SYNC] play voice=%x enabled=%u ns=%llu queuedLeft=%zu startByte=%llu left=%x right=%x channels=%u frequency=%u volume=%u queuedRight=%zu\n",voice,playing?1:0,
            static_cast<unsigned long long>(v.startNs),c==channels.end()?0:c->second.pcm.size(),static_cast<unsigned long long>(v.startByte),
            left,right,v.channels,v.frequency,v.volume,rightChannel==channels.end()?0:rightChannel->second.pcm.size());
    }
    if(playing!=v.playing) ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::Voice,voice,left,right,v.channels,v.frequency,playing?1u:0u,channels.find(left)==channels.end()?0u:channels.find(left)->second.consumed,outputFrames);
    v.playing=playing;
}
// Natural end of a stream: play out the PCM already queued for this voice, then stop (renderLocked).
// configure(playing=false) alone remains an immediate pause/stop that retains or discards nothing.
void drain(uint32_t voice) {
    std::lock_guard<std::mutex> lock(mutex);
    auto it=voices.find(voice);
    if (it==voices.end() || !it->second.playing) return;
    const auto li=channels.find(it->second.left);
    if (li==channels.end() || li->second.pcm.empty()) return;
    it->second.draining=true;it->second.lateSamples=0;
}
size_t queuedSamples(uint32_t key) { std::lock_guard<std::mutex> lock(mutex);auto i=channels.find(key);return i==channels.end()?0:i->second.pcm.size(); }
uint64_t consumed(uint32_t key) { std::lock_guard<std::mutex> lock(mutex);tickLocked();auto i=channels.find(key);return i==channels.end()?0:i->second.consumed; }
void discard(uint32_t key) { std::lock_guard<std::mutex> lock(mutex);auto i=channels.find(key);if(i!=channels.end()){i->second.pcm.clear();i->second.consumed=i->second.queued;} }
// RNA destruction is an immediate lifecycle boundary, not a natural-end drain.
// Keep shared channel queues and other voices intact; ring ownership is separate.
void release(uint32_t voice) {
    std::lock_guard<std::mutex> lock(mutex);
    voices.erase(voice);
}
void reset() { std::lock_guard<std::mutex> lock(mutex);reoAudioResetStreams();channels.clear();voices.clear();externalClock=false;lastTick=std::chrono::steady_clock::now(); }
void shutdown() {
    if (ready && IsAudioDeviceReady()) { StopAudioStream(stream);UnloadAudioStream(stream); }
    ready=false;stream={};reset();
    ps2_reo_sound::reset();
}
}
