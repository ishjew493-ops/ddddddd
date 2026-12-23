#include "stdafx.h"

#include "V8DataModel/VideoFrame.h"
#include "V8DataModel/ContentProvider.h"
#include "V8DataModel/DataModel.h"
#include "Util/RunStateOwner.h"
#include "GfxBase/Adorn.h"
#include "WebmDecoder.h"

extern std::string b16SiteDomain;

int  b16PcmOpen(int rate, int channels);
void b16PcmClose(int id);
void b16PcmPush(int id, const short* pcm, int frames);
void b16PcmFlush(int id);
void b16PcmSetState(int id, bool playing, float volume);

namespace RBX
{
	const char* const sVideoFrame = "VideoFrame";

	static Reflection::PropDescriptor<VideoFrame, ContentId> prop_Video("Video", category_Data, &VideoFrame::getVideo, &VideoFrame::setVideo);
	static Reflection::PropDescriptor<VideoFrame, bool> prop_Playing("Playing", category_Behavior, &VideoFrame::getPlaying, &VideoFrame::setPlaying);
	static Reflection::PropDescriptor<VideoFrame, bool> prop_Looped("Looped", category_Behavior, &VideoFrame::getLooped, &VideoFrame::setLooped);
	static Reflection::PropDescriptor<VideoFrame, float> prop_Volume("Volume", category_Behavior, &VideoFrame::getVolume, &VideoFrame::setVolume);
	static Reflection::PropDescriptor<VideoFrame, double> prop_TimePosition("TimePosition", category_Behavior, &VideoFrame::getTimePosition, &VideoFrame::setTimePosition);
	static Reflection::PropDescriptor<VideoFrame, double> prop_TimeLength("TimeLength", category_Data, &VideoFrame::getTimeLength, NULL);
	static Reflection::PropDescriptor<VideoFrame, bool> prop_IsLoaded("IsLoaded", category_Data, &VideoFrame::getIsLoaded, NULL);
	static Reflection::PropDescriptor<VideoFrame, Vector2> prop_Resolution("Resolution", category_Data, &VideoFrame::getResolution, NULL);

	static Reflection::BoundFuncDesc<VideoFrame, void()> func_Play(&VideoFrame::play, "Play", Security::None);
	static Reflection::BoundFuncDesc<VideoFrame, void()> func_Pause(&VideoFrame::pause, "Pause", Security::None);

	static Reflection::EventDesc<VideoFrame, void()> event_Played(&VideoFrame::playedSignal, "Played");
	static Reflection::EventDesc<VideoFrame, void()> event_Paused(&VideoFrame::pausedSignal, "Paused");
	static Reflection::EventDesc<VideoFrame, void()> event_Ended(&VideoFrame::endedSignal, "Ended");
	static Reflection::EventDesc<VideoFrame, void()> event_Loaded(&VideoFrame::loadedSignal, "Loaded");

	struct VideoFrame::LoadState
	{
		std::mutex m;
		shared_ptr<const std::string> data;
		bool done;
		int result;
		shared_ptr<std::exception> ex;
		LoadState() : done(false), result(-1) {}
	};

	VideoFrame::VideoFrame()
		: DescribedCreatable<VideoFrame, GuiLabel, sVideoFrame>("VideoFrame")
		, playing(false)
		, looped(false)
		, volume(0.5f)
		, timePosition(0.0)
		, timeLength(0.0)
		, isLoaded(false)
		, resolution(Vector2(0, 0))
		, clock(0.0)
		, audioId(0), audioFed(0), audioRate(0)
		, pendingFrame(false)
		, frameW(0), frameH(0)
		, textureW(0), textureH(0)
	{
	}

	VideoFrame::~VideoFrame()
	{
		if (audioId) { b16PcmClose(audioId); audioId = 0; }
		decoder.reset();
	}

	void VideoFrame::onServiceProvider(ServiceProvider* oldProvider, ServiceProvider* newProvider)
	{
		GuiLabel::onServiceProvider(oldProvider, newProvider);
		onServiceProviderHeartbeatInstance(oldProvider, newProvider);
	}

	void VideoFrame::unloadVideo()
	{
		if (audioId) { b16PcmClose(audioId); audioId = 0; }
		audioFed = 0;
		decoder.reset();
		loadState.reset();
		loadedVideo.clear();
		{
			std::lock_guard<std::mutex> l(frameMutex);
			pendingFrame = false;
			pendingRgba.clear();
		}
		clock = 0.0;
		if (timeLength != 0.0 || isLoaded)
		{
			timeLength = 0.0;
			isLoaded = false;
			resolution = Vector2(0, 0);
			raisePropertyChanged(prop_TimeLength);
			raisePropertyChanged(prop_IsLoaded);
			raisePropertyChanged(prop_Resolution);
		}
	}

	void VideoFrame::beginLoad()
	{
		if (video.empty())
			return;
		std::string url = video;
		{
			size_t p;
			if ((p = url.find("www.better16.wtf")) != std::string::npos) url.replace(p, 16, "assetgame." + b16SiteDomain);
		}

		ContentProvider* cp = ServiceProvider::find<ContentProvider>(this);
		if (!cp)
			return;
		loadedVideo = video;

		std::shared_ptr<LoadState> state = std::make_shared<LoadState>();
		loadState = state;
		cp->loadContentString(ContentId(url), 1.0f,
			[state](AsyncHttpQueue::RequestResult res, shared_ptr<const std::string> data, shared_ptr<std::exception> ex)
			{
				std::lock_guard<std::mutex> l(state->m);
				state->result = (int)res;
				state->ex = ex;
				state->data = data;
				state->done = true;
			});
	}

	void VideoFrame::setVideo(ContentId v)
	{
		setVideoString(v.toString());
	}

	void VideoFrame::setVideoString(const std::string& value)
	{
		if (video != value)
		{
			video = value;
			timePosition = 0.0;
			unloadVideo();
			raisePropertyChanged(prop_Video);
			beginLoad();
		}
	}

	void VideoFrame::setPlaying(bool value)
	{
		if (value)
			play();
		else
			pause();
	}

	void VideoFrame::setLooped(bool value)
	{
		if (looped != value)
		{
			looped = value;
			raisePropertyChanged(prop_Looped);
		}
	}

	void VideoFrame::setVolume(float value)
	{
		value = G3D::clamp(value, 0.0f, 10.0f);
		if (volume != value)
		{
			volume = value;
			raisePropertyChanged(prop_Volume);
		}
	}

	void VideoFrame::setTimePosition(double value)
	{
		if (value < 0.0) value = 0.0;
		if (timePosition != value)
		{
			timePosition = value;
			clock = value;
			if (decoder)
				decoder->seek(value);
			if (audioId)
			{
				b16PcmFlush(audioId);
				audioFed = (long long)(value * audioRate);
			}
			raisePropertyChanged(prop_TimePosition);
		}
	}

	void VideoFrame::play()
	{
		if (!playing)
		{
			playing = true;
			raisePropertyChanged(prop_Playing);
			playedSignal();
		}
	}

	void VideoFrame::pause()
	{
		if (playing)
		{
			playing = false;
			raisePropertyChanged(prop_Playing);
			pausedSignal();
		}
	}

	void VideoFrame::onHeartbeat(const Heartbeat& event)
	{
		if (!loadState && !decoder && video != loadedVideo)
			beginLoad();

		if (loadState && !decoder)
		{
			shared_ptr<const std::string> data;
			bool done;
			{
				std::lock_guard<std::mutex> l(loadState->m);
				done = loadState->done;
				data = loadState->data;
			}
			if (done)
			{
				loadState.reset();
				if (data && !data->empty())
				{
					std::unique_ptr<WebmDecoder> d(new WebmDecoder());
					std::string err;
					if (d->open(*data, err))
					{
						decoder = std::move(d);
						frameW = decoder->getWidth();
						frameH = decoder->getHeight();
						timeLength = decoder->getDuration();
						resolution = Vector2((float)decoder->getSourceWidth(), (float)decoder->getSourceHeight());
						isLoaded = true;
						clock = timePosition;
						if (timePosition > 0.0)
							decoder->seek(timePosition);
						decoder->start();
						if (decoder->hasAudio())
						{
							audioRate = decoder->getAudioRate();
							audioFed = (long long)(clock * audioRate);
							audioId = b16PcmOpen(audioRate, decoder->getAudioChannels());
						}
						raisePropertyChanged(prop_TimeLength);
						raisePropertyChanged(prop_Resolution);
						raisePropertyChanged(prop_IsLoaded);
						loadedSignal();
					}
				}
			}
		}

		if (!decoder)
			return;

		if (playing)
		{
			clock += event.wallStep;

			if (decoder->reachedEnd(clock))
			{
				if (looped)
				{
					clock = 0.0;
					decoder->seek(0.0);
					timePosition = 0.0;
					if (audioId) { b16PcmFlush(audioId); audioFed = 0; }
				}
				else
				{
					playing = false;
					timePosition = timeLength;
					clock = timeLength;
					raisePropertyChanged(prop_Playing);
					raisePropertyChanged(prop_TimePosition);
					endedSignal();
					return;
				}
			}
			else
			{
				timePosition = clock;
				raisePropertyChanged(prop_TimePosition);
			}
		}

		if (audioId)
		{
			b16PcmSetState(audioId, playing, volume);
			if (playing)
			{
				long long target = (long long)((clock + 0.35) * audioRate);
				if (target - audioFed > (long long)(audioRate * 0.6))
				{
					b16PcmFlush(audioId);
					audioFed = (long long)(clock * audioRate);
				}
				short buf[4800 * 2];
				while (audioFed < target)
				{
					size_t want = (size_t)std::min<long long>(target - audioFed, 4800);
					size_t got = decoder->readAudio((size_t)audioFed, buf, want);
					if (!got) break;
					b16PcmPush(audioId, buf, (int)got);
					audioFed += (long long)got;
				}
			}
		}

		std::vector<unsigned char> rgba;
		if (decoder->getFrame(clock, rgba))
		{
			std::lock_guard<std::mutex> l(frameMutex);
			pendingRgba.swap(rgba);
			pendingFrame = true;
		}
	}

	void VideoFrame::render2d(Adorn* adorn)
	{
		if (this->getBackgroundTransparency() < 1.0)
			render2dImpl(adorn, getRenderBackgroundColor4());

		{
			std::lock_guard<std::mutex> l(frameMutex);
			if (pendingFrame && frameW > 0 && frameH > 0 && (int)pendingRgba.size() >= frameW * frameH * 4)
			{
				if (!texture || textureW != frameW || textureH != frameH)
				{
					texture = adorn->createDynamicTextureProxy(frameW, frameH);
					textureW = frameW;
					textureH = frameH;
				}
				if (texture)
					adorn->updateDynamicTexture(texture, &pendingRgba[0], frameW, frameH);
				pendingFrame = false;
			}
		}

		if (!texture)
			return;

		Rect2D rect = getRect2D();
		Color4 white(1.0f, 1.0f, 1.0f, 1.0f);
		adorn->setTexture(0, texture);
		GuiObject* clippingObject = firstAncestorClipping();
		if (clippingObject == NULL || !absoluteRotation.empty())
			adorn->rect2d(rect, Vector2(0, 0), Vector2(1, 1), white, absoluteRotation);
		else
			adorn->rect2d(rect, Vector2(0, 0), Vector2(1, 1), white, clippingObject->getClippedRect());
		adorn->setTexture(0, TextureProxyBaseRef());
	}

	void VideoFrame::renderBackground2d(Adorn* adorn)
	{
	}
}
