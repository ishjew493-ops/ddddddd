#include "WebmDecoder.h"
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <cstdio>

extern "C" {
#include "vpx/vpx_decoder.h"
#include "vpx/vp8dx.h"
}
#include "mkvparser.hpp"

#include "opus.h"
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_HEADER_ONLY
#include "stb/stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

namespace RBX
{
namespace
{
	class MemReader : public mkvparser::IMkvReader
	{
	public:
		MemReader(const std::string& d) : data(d) {}
		virtual int Read(long long pos, long len, unsigned char* buf)
		{
			if (pos < 0 || len < 0 || pos + len > (long long)data.size()) return -1;
			if (len) memcpy(buf, data.data() + pos, (size_t)len);
			return 0;
		}
		virtual int Length(long long* total, long long* available)
		{
			if (total) *total = (long long)data.size();
			if (available) *available = (long long)data.size();
			return 0;
		}
		virtual ~MemReader() {}
	private:
		const std::string& data;
	};

	inline unsigned char clip8(int v) { return v < 0 ? 0 : (v > 255 ? 255 : (unsigned char)v); }
}

WebmDecoder::WebmDecoder()
	: srcW(0), srcH(0), outW(0), outH(0), codec(0), duration(0), quit(false), seekReq(false), seekTarget(0)
	, nextIdx(0), seqCounter(0), lastDelivered(0), haveDelivered(false)
	, audioCodec(0), audioRate(0), audioCh(0), audioPreSkip(0), aquit(false)
{
}

WebmDecoder::~WebmDecoder()
{
	stop();
}

bool WebmDecoder::open(const std::string& data, std::string& err)
{
	MemReader reader(data);
	long long pos = 0;
	mkvparser::EBMLHeader ebml;
	if (ebml.Parse(&reader, pos) != 0) { err = "not a WebM/Matroska file"; return false; }

	mkvparser::Segment* seg = NULL;
	if (mkvparser::Segment::CreateInstance(&reader, pos, seg) != 0 || !seg) { err = "bad segment"; return false; }
	if (seg->Load() < 0) { delete seg; err = "segment load failed"; return false; }

	const mkvparser::Tracks* tracks = seg->GetTracks();
	long long trackNum = -1;
	if (tracks)
	{
		for (unsigned long i = 0; i < tracks->GetTracksCount(); ++i)
		{
			const mkvparser::Track* t = tracks->GetTrackByIndex(i);
			if (!t || t->GetType() != 1) continue;
			const char* id = t->GetCodecId();
			if (!id) continue;
			if (strcmp(id, "V_VP8") == 0) codec = 8;
			else if (strcmp(id, "V_VP9") == 0) codec = 9;
			else continue;
			trackNum = t->GetNumber();
			const mkvparser::VideoTrack* vt = static_cast<const mkvparser::VideoTrack*>(t);
			srcW = (int)vt->GetWidth();
			srcH = (int)vt->GetHeight();
			break;
		}
	}
	if (trackNum < 0) { delete seg; err = "no VP8/VP9 video track"; return false; }

	// first audio track (Opus or Vorbis)
	long long audioTrackNum = -1;
	if (tracks)
	{
		for (unsigned long i = 0; i < tracks->GetTracksCount(); ++i)
		{
			const mkvparser::Track* t = tracks->GetTrackByIndex(i);
			if (!t || t->GetType() != 2) continue;
			const char* id = t->GetCodecId();
			if (!id) continue;
			size_t psz = 0;
			const unsigned char* priv = t->GetCodecPrivate(psz);
			if (!priv || psz == 0) continue;
			const mkvparser::AudioTrack* at = static_cast<const mkvparser::AudioTrack*>(t);
			if (strcmp(id, "A_OPUS") == 0 && psz >= 19 && memcmp(priv, "OpusHead", 8) == 0)
			{
				int ch = priv[9];
				if (ch < 1 || ch > 2 || priv[18] != 0) continue;
				audioCodec = 1; audioCh = ch; audioRate = 48000;
				audioPreSkip = priv[10] | (priv[11] << 8);
			}
			else if (strcmp(id, "A_VORBIS") == 0 && psz > 3 && priv[0] == 2)
			{
				int ch = at->GetChannels() > 0 ? (int)at->GetChannels() : 2;
				audioCodec = 2; audioCh = ch > 2 ? 2 : ch;
				audioRate = (int)(at->GetSamplingRate() + 0.5);
				if (audioRate <= 0) audioRate = 44100;
			}
			else continue;
			audioPriv.assign((const char*)priv, psz);
			audioTrackNum = t->GetNumber();
			break;
		}
	}

	const mkvparser::Cluster* cluster = seg->GetFirst();
	while (cluster && !cluster->EOS())
	{
		const mkvparser::BlockEntry* entry = cluster->GetFirst();
		while (entry && !entry->EOS())
		{
			const mkvparser::Block* block = entry->GetBlock();
			if (block && audioTrackNum >= 0 && block->GetTrackNumber() == audioTrackNum)
			{
				for (int f = 0; f < block->GetFrameCount(); ++f)
				{
					const mkvparser::Block::Frame& fr = block->GetFrame(f);
					Packet p;
					p.t = (double)block->GetTime(cluster) / 1.0e9;
					p.key = true;
					p.d.resize((size_t)fr.len);
					if (fr.len > 0 && fr.Read(&reader, (unsigned char*)&p.d[0]) != 0) continue;
					apackets.push_back(p);
				}
			}
			else if (block && block->GetTrackNumber() == trackNum)
			{
				for (int f = 0; f < block->GetFrameCount(); ++f)
				{
					const mkvparser::Block::Frame& fr = block->GetFrame(f);
					Packet p;
					p.t = (double)block->GetTime(cluster) / 1.0e9;
					p.key = block->IsKey();
					p.d.resize((size_t)fr.len);
					if (fr.len > 0 && fr.Read(&reader, (unsigned char*)&p.d[0]) != 0) continue;
					packets.push_back(p);
				}
			}
			entry = cluster->GetNext(entry);
		}
		cluster = seg->GetNext(cluster);
	}
	delete seg;

	if (apackets.empty()) { audioCodec = 0; audioCh = 0; audioRate = 0; }

	if (packets.empty()) { err = "no video packets"; return false; }
	duration = packets.back().t;
	if (packets.size() > 1) duration += (packets.back().t - packets[packets.size() - 2].t);

	if (srcW <= 0 || srcH <= 0) { err = "bad video size"; return false; }
	outW = srcW; outH = srcH;
	if (outW > 640) { outH = (int)((long long)outH * 640 / outW); outW = 640; }
	outW &= ~1; outH &= ~1;
	if (outW < 2) outW = 2;
	if (outH < 2) outH = 2;
	return true;
}

void WebmDecoder::start()
{
	if (th.joinable() || packets.empty()) return;
	quit = false;
	th = std::thread(&WebmDecoder::threadMain, this);
	if (audioCodec && !ath.joinable())
	{
		aquit = false;
		ath = std::thread(&WebmDecoder::audioMain, this);
	}
}

void WebmDecoder::stop()
{
	aquit = true;
	if (ath.joinable()) ath.join();
	if (th.joinable())
	{
		{
			std::lock_guard<std::mutex> l(mtx);
			quit = true;
		}
		cv.notify_all();
		th.join();
	}
}

void WebmDecoder::seek(double seconds)
{
	{
		std::lock_guard<std::mutex> l(mtx);
		seekReq = true;
		seekTarget = seconds < 0 ? 0 : seconds;
	}
	cv.notify_all();
}

bool WebmDecoder::decodeOne(void* vctx, const Packet& p, double dropBefore)
{
	vpx_codec_ctx_t* ctx = (vpx_codec_ctx_t*)vctx;
	if (vpx_codec_decode(ctx, (const uint8_t*)p.d.data(), (unsigned int)p.d.size(), NULL, 0) != 0)
	{
#ifdef RZ_DEBUG
		fprintf(stderr, "decode err: %s\n", vpx_codec_error(ctx));
#endif
		return false;
	}
	vpx_codec_iter_t iter = NULL;
	vpx_image_t* img = vpx_codec_get_frame(ctx, &iter);
	if (!img) return true;
	if (p.t < dropBefore) return true;
	if (img->fmt != VPX_IMG_FMT_I420) return true;

	Frame f;
	f.pts = p.t;
	f.rgba.resize((size_t)outW * outH * 4);
	const int dw = (int)img->d_w, dh = (int)img->d_h;
	unsigned char* out = &f.rgba[0];
	for (int y = 0; y < outH; ++y)
	{
		int sy = (int)((long long)y * dh / outH);
		const unsigned char* yr = img->planes[0] + (size_t)sy * img->stride[0];
		const unsigned char* ur = img->planes[1] + (size_t)(sy >> 1) * img->stride[1];
		const unsigned char* vr = img->planes[2] + (size_t)(sy >> 1) * img->stride[2];
		for (int x = 0; x < outW; ++x)
		{
			int sx = (int)((long long)x * dw / outW);
			int Y = yr[sx] - 16, U = ur[sx >> 1] - 128, V = vr[sx >> 1] - 128;
			int c = 298 * Y;
			out[0] = clip8((c + 409 * V + 128) >> 8);
			out[1] = clip8((c - 100 * U - 208 * V + 128) >> 8);
			out[2] = clip8((c + 516 * U + 128) >> 8);
			out[3] = 255;
			out += 4;
		}
	}
	std::lock_guard<std::mutex> l(mtx);
	f.seq = ++seqCounter;
	queue.push_back(std::move(f));
	return true;
}

void WebmDecoder::threadMain()
{
	vpx_codec_ctx_t ctx;
	bool haveCtx = false;
	double dropBefore = 0;

	for (;;)
	{
		{
			std::unique_lock<std::mutex> l(mtx);
			// wait while the queue is full and nothing to do
			cv.wait(l, [this] { return quit || seekReq || queue.size() < 8; });
			if (quit) break;
			if (seekReq)
			{
				seekReq = false;
				queue.clear();
				haveDelivered = false;
				// find the keyframe at or before the target
				size_t idx = 0;
				for (size_t i = 0; i < packets.size(); ++i)
				{
					if (packets[i].t > seekTarget) break;
					if (packets[i].key) idx = i;
				}
				nextIdx = idx;
				dropBefore = seekTarget;
				if (haveCtx) { vpx_codec_destroy(&ctx); haveCtx = false; }
			}
		}

		if (!haveCtx)
		{
			vpx_codec_dec_cfg_t cfg;
			memset(&cfg, 0, sizeof(cfg));
			cfg.threads = 1;
			vpx_codec_iface_t* iface = codec == 9 ? vpx_codec_vp9_dx() : vpx_codec_vp8_dx();
			if (vpx_codec_dec_init(&ctx, iface, &cfg, 0) != 0) return;
			haveCtx = true;
		}

		size_t idx;
		{
			std::lock_guard<std::mutex> l(mtx);
			idx = nextIdx;
			if (idx >= packets.size())
			{
				// finished: idle until a seek or quit
			}
			else
				nextIdx++;
		}
		if (idx >= packets.size())
		{
			std::unique_lock<std::mutex> l(mtx);
			cv.wait(l, [this] { return quit || seekReq; });
			if (quit) break;
			continue;
		}
		decodeOne(&ctx, packets[idx], dropBefore);
	}
	if (haveCtx) vpx_codec_destroy(&ctx);
}

// ------------------------------------------------------------------ audio
size_t WebmDecoder::readAudio(size_t startFrame, short* out, size_t maxFrames)
{
	if (audioCh <= 0) return 0;
	std::lock_guard<std::mutex> l(amtx);
	size_t total = pcm.size() / (size_t)audioCh;
	if (startFrame >= total) return 0;
	size_t n = total - startFrame;
	if (n > maxFrames) n = maxFrames;
	memcpy(out, &pcm[startFrame * (size_t)audioCh], n * (size_t)audioCh * sizeof(short));
	return n;
}

void WebmDecoder::audioMain()
{
	// keep the memory bounded: at most ~30 minutes of audio
	size_t reserve = (size_t)((duration > 0 ? duration : 60.0) * audioRate * audioCh);
	if (reserve > (size_t)audioRate * audioCh * 1800) reserve = (size_t)audioRate * audioCh * 1800;
	{
		std::lock_guard<std::mutex> l(amtx);
		pcm.reserve(reserve + 65536);
	}
	if (audioCodec == 1) decodeOpus();
	else if (audioCodec == 2) decodeVorbis();
}

void WebmDecoder::decodeOpus()
{
	int err = 0;
	OpusDecoder* dec = opus_decoder_create(48000, audioCh, &err);
	if (!dec || err != OPUS_OK) return;
	std::vector<short> buf(5760 * audioCh);
	long long skip = audioPreSkip;
	const size_t maxSamples = (size_t)48000 * audioCh * 1800;
	for (size_t i = 0; i < apackets.size() && !aquit; ++i)
	{
		const std::string& d = apackets[i].d;
		int n = opus_decode(dec, (const unsigned char*)d.data(), (opus_int32)d.size(), &buf[0], 5760, 0);
		if (n <= 0) continue;
		int from = 0;
		if (skip > 0) { from = (int)std::min<long long>(skip, n); skip -= from; }
		if (from >= n) continue;
		std::lock_guard<std::mutex> l(amtx);
		if (pcm.size() > maxSamples) break;
		pcm.insert(pcm.end(), buf.begin() + (size_t)from * audioCh, buf.begin() + (size_t)n * audioCh);
	}
	opus_decoder_destroy(dec);
}

namespace
{
	void oggPage(std::string& o, int flags, unsigned long long granule, unsigned serial, unsigned seq,
		const std::vector<std::pair<const unsigned char*, size_t> >& pkts)
	{
		std::vector<unsigned char> segs;
		size_t total = 0;
		for (size_t i = 0; i < pkts.size(); ++i)
		{
			size_t n = pkts[i].second;
			total += n;
			while (n >= 255) { segs.push_back(255); n -= 255; }
			segs.push_back((unsigned char)n);
		}
		if (segs.size() > 255) return;   // packet too large for one page; skipped
		o.append("OggS", 4);
		o.push_back(0);
		o.push_back((char)flags);
		for (int i = 0; i < 8; ++i) o.push_back((char)((granule >> (8 * i)) & 0xff));
		for (int i = 0; i < 4; ++i) o.push_back((char)((serial >> (8 * i)) & 0xff));
		for (int i = 0; i < 4; ++i) o.push_back((char)((seq >> (8 * i)) & 0xff));
		o.append(4, '\0');   // crc is not checked by stb_vorbis
		o.push_back((char)segs.size());
		o.append((const char*)&segs[0], segs.size());
		for (size_t i = 0; i < pkts.size(); ++i)
			o.append((const char*)pkts[i].first, pkts[i].second);
		(void)total;
	}
}

void WebmDecoder::decodeVorbis()
{
	const unsigned char* p = (const unsigned char*)audioPriv.data();
	size_t sz = audioPriv.size();
	size_t pos = 1;
	size_t len1 = 0, len2 = 0;
	while (pos < sz && p[pos] == 255) { len1 += 255; ++pos; }
	if (pos >= sz) return;
	len1 += p[pos++];
	while (pos < sz && p[pos] == 255) { len2 += 255; ++pos; }
	if (pos >= sz) return;
	len2 += p[pos++];
	if (pos + len1 + len2 >= sz) return;
	const unsigned char* h1 = p + pos;
	const unsigned char* h2 = h1 + len1;
	const unsigned char* h3 = h2 + len2;
	size_t len3 = sz - (pos + len1 + len2);

	std::string ogg;
	ogg.reserve(audioPriv.size() + apackets.size() * 40);
	std::vector<std::pair<const unsigned char*, size_t> > pk;
	unsigned seq = 0;
	pk.push_back(std::make_pair(h1, len1));
	oggPage(ogg, 2, 0, 1, seq++, pk);
	pk.clear();
	pk.push_back(std::make_pair(h2, len2));
	pk.push_back(std::make_pair(h3, len3));
	oggPage(ogg, 0, 0, 1, seq++, pk);
	for (size_t i = 0; i < apackets.size(); ++i)
	{
		pk.clear();
		pk.push_back(std::make_pair((const unsigned char*)apackets[i].d.data(), apackets[i].d.size()));
		// granule = end time of this packet (approximate; only the final page's value matters, for trimming)
		double tEnd = (i + 1 < apackets.size()) ? apackets[i + 1].t : (duration > apackets[i].t ? duration : apackets[i].t);
		bool last = (i + 1 == apackets.size());
		oggPage(ogg, last ? 4 : 0, (unsigned long long)(tEnd * audioRate), 1, seq++, pk);
	}

	int err = 0;
	stb_vorbis* v = stb_vorbis_open_memory((const unsigned char*)ogg.data(), (int)ogg.size(), &err, NULL);
	if (!v) return;
	stb_vorbis_info info = stb_vorbis_get_info(v);
	const int ch = audioCh;
	const size_t maxSamples = (size_t)(info.sample_rate ? info.sample_rate : 44100) * ch * 1800;
	std::vector<short> buf(4096 * ch);
	while (!aquit)
	{
		int n = stb_vorbis_get_samples_short_interleaved(v, ch, &buf[0], (int)buf.size());
		if (n <= 0) break;
		std::lock_guard<std::mutex> l(amtx);
		if (pcm.size() > maxSamples) break;
		pcm.insert(pcm.end(), buf.begin(), buf.begin() + (size_t)n * ch);
	}
	stb_vorbis_close(v);
}

bool WebmDecoder::getFrame(double now, std::vector<unsigned char>& rgba)
{
	bool got = false;
	{
		std::lock_guard<std::mutex> l(mtx);
		while (queue.size() >= 2 && queue[1].pts <= now)
			queue.pop_front();
		if (!queue.empty() && queue.front().pts <= now + 0.0005 && (!haveDelivered || queue.front().seq != lastDelivered))
		{
			rgba = queue.front().rgba;
			lastDelivered = queue.front().seq;
			haveDelivered = true;
			got = true;
		}
	}
	cv.notify_all();
	return got;
}

bool WebmDecoder::reachedEnd(double now)
{
	std::lock_guard<std::mutex> l(mtx);
	return nextIdx >= packets.size() && queue.size() <= 1 && now >= duration;
}

}
