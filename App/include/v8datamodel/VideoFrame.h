#pragma once
#include "util/ContentId.h"

#include "V8DataModel/GuiObject.h"
#include "Util/HeartbeatInstance.h"
#include "GfxBase/TextureProxyBase.h"
#include <memory>
#include <mutex>
#include <vector>

namespace RBX
{
	class WebmDecoder;

	extern const char* const sVideoFrame;

	// native VideoFrame (WebM VP8/VP9 playback + Opus/Vorbis audio)
	class VideoFrame
		: public DescribedCreatable<VideoFrame, GuiLabel, sVideoFrame>
		, public HeartbeatInstance
	{
	public:
		VideoFrame();
		~VideoFrame();

		ContentId getVideo() const { return ContentId(video); }
		void setVideo(ContentId value);
		void setVideoString(const std::string& value);

		bool getPlaying() const { return playing; }
		void setPlaying(bool value);

		bool getLooped() const { return looped; }
		void setLooped(bool value);

		float getVolume() const { return volume; }
		void setVolume(float value);

		double getTimePosition() const { return timePosition; }
		void setTimePosition(double value);

		double getTimeLength() const { return timeLength; }
		bool getIsLoaded() const { return isLoaded; }
		Vector2 getResolution() const { return resolution; }

		void play();
		void pause();

		rbx::signal<void()> playedSignal;
		rbx::signal<void()> pausedSignal;
		rbx::signal<void()> endedSignal;
		rbx::signal<void()> loadedSignal;

		/*override*/ void render2d(Adorn* adorn);
		/*override*/ void renderBackground2d(Adorn* adorn);

	protected:
		/*override*/ void onServiceProvider(ServiceProvider* oldProvider, ServiceProvider* newProvider);
		/*implement*/ void onHeartbeat(const Heartbeat& event);

	private:
		struct LoadState;

		void unloadVideo();
		void beginLoad();

		std::string video;
		bool playing;
		bool looped;
		float volume;
		double timePosition;
		double timeLength;
		bool isLoaded;
		Vector2 resolution;

		// playback
		std::string loadedVideo;
		std::shared_ptr<LoadState> loadState;
		std::unique_ptr<WebmDecoder> decoder;
		double clock;

		// audio
		int audioId;
		long long audioFed;   // frames of decoded audio already pushed to the output
		int audioRate;

		// shared with the render thread
		std::mutex frameMutex;
		std::vector<unsigned char> pendingRgba;
		bool pendingFrame;
		int frameW, frameH;
		TextureProxyBaseRef texture;
		int textureW, textureH;
	};
}
