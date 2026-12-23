#pragma once
// minimal WebM (VP8/VP9) software video decoder used by VideoFrame.
#include <string>
#include <vector>
#include <deque>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <memory>

namespace RBX
{
	class WebmDecoder
	{
	public:
		WebmDecoder();
		~WebmDecoder();

		// Parses the container (blocking, fast). Returns false and fills err on failure.
		bool open(const std::string& data, std::string& err);
		void start();   // start the decode thread
		void stop();

		int getWidth() const { return outW; }          // size of delivered frames
		int getHeight() const { return outH; }
		int getSourceWidth() const { return srcW; }
		int getSourceHeight() const { return srcH; }
		double getDuration() const { return duration; }

		void seek(double seconds);   // asynchronous

		// Returns true when a newer frame than the last delivered one is available for time 'now'.
		// 'rgba' receives outW*outH*4 bytes.
		bool getFrame(double now, std::vector<unsigned char>& rgba);
		bool reachedEnd(double now);

		// audio (Opus / Vorbis), decoded to 16-bit interleaved PCM on a background thread
		bool hasAudio() const { return audioCh > 0; }
		int getAudioRate() const { return audioRate; }
		int getAudioChannels() const { return audioCh; }
		// copies up to maxFrames frames starting at startFrame; returns frames copied (0 = not decoded yet / end)
		size_t readAudio(size_t startFrame, short* out, size_t maxFrames);

	private:
		struct Packet { double t; bool key; std::string d; };
		struct Frame { double pts; unsigned seq; std::vector<unsigned char> rgba; };

		void threadMain();
		void audioMain();
		void decodeOpus();
		void decodeVorbis();
		bool decodeOne(void* ctx, const Packet& p, double dropBefore);

		std::vector<Packet> packets;
		int srcW, srcH, outW, outH;
		int codec; // 8 or 9
		double duration;

		std::thread th;
		std::mutex mtx;
		std::condition_variable cv;
		std::deque<Frame> queue;
		bool quit;
		bool seekReq;
		double seekTarget;
		size_t nextIdx;
		unsigned seqCounter;
		unsigned lastDelivered;
		bool haveDelivered;

		// audio
		std::vector<Packet> apackets;
		std::string audioPriv;
		int audioCodec;   // 0 none, 1 opus, 2 vorbis
		int audioRate, audioCh, audioPreSkip;
		std::thread ath;
		std::mutex amtx;
		std::vector<short> pcm;
		std::atomic<bool> aquit;
	};
}
