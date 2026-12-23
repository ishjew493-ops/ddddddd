#include "stdafx.h"

#include <mutex>
#include <map>
#include <deque>
#include <vector>
#include <Unknwn.h>
#include <wrl.h>
#include <ppltasks.h>

MIDL_INTERFACE("5B0D3235-4DBA-4D44-865E-8F1D0E4FD04D")
IB16PcmBufferByteAccess : IUnknown
{
	virtual HRESULT STDMETHODCALLTYPE GetBuffer(BYTE** value, UINT32* capacity) = 0;
};

namespace
{
	using namespace Windows::Media::Audio;

	struct Stream
	{
		AudioFrameInputNode^ node;
		int rate, channels;
		std::deque<short> q;
		bool playing;
		float volume;
		Stream() : node(nullptr), rate(48000), channels(2), playing(false), volume(1.0f) {}
	};

	std::mutex g_lock;
	AudioGraph^ g_graph = nullptr;
	AudioDeviceOutputNode^ g_out = nullptr;
	bool g_starting = false;
	bool g_ready = false;
	int g_nextId = 1;
	std::map<int, Stream> g_streams;
	std::vector<int> g_pendingNodes;

	bool getFloatBuffer(Windows::Media::AudioBuffer^ buf, Windows::Foundation::IMemoryBufferReference^& ref, float*& data, unsigned& count)
	{
		ref = buf->CreateReference();
		Microsoft::WRL::ComPtr<IInspectable> insp(reinterpret_cast<IInspectable*>(ref));
		Microsoft::WRL::ComPtr<IB16PcmBufferByteAccess> access;
		if (FAILED(insp.As(&access))) return false;
		BYTE* bytes = nullptr; UINT32 cap = 0;
		if (FAILED(access->GetBuffer(&bytes, &cap))) return false;
		data = reinterpret_cast<float*>(bytes);
		count = cap / sizeof(float);
		return true;
	}

	void feed(int id, AudioFrameInputNode^ node, unsigned required)
	{
		if (required == 0) return;
		int ch = 2;
		{
			std::lock_guard<std::mutex> lk(g_lock);
			auto it = g_streams.find(id);
			if (it == g_streams.end()) return;
			ch = it->second.channels;
		}
		Windows::Media::AudioFrame^ frame = ref new Windows::Media::AudioFrame(required * ch * sizeof(float));
		{
			Windows::Media::AudioBuffer^ buf = frame->LockBuffer(Windows::Media::AudioBufferAccessMode::Write);
			Windows::Foundation::IMemoryBufferReference^ ref;
			float* data = nullptr; unsigned count = 0;
			if (!getFloatBuffer(buf, ref, data, count)) return;
			std::lock_guard<std::mutex> lk(g_lock);
			auto it = g_streams.find(id);
			Stream* s = (it != g_streams.end()) ? &it->second : nullptr;
			for (unsigned i = 0; i < required; ++i)
			{
				for (int c = 0; c < ch; ++c)
				{
					unsigned idx = i * ch + c;
					if (idx >= count) break;
					float v = 0.f;
					if (s && s->playing && s->q.size() >= (size_t)ch)
					{
						v = (float)s->q.front() * (1.0f / 32768.0f) * s->volume;
						s->q.pop_front();
					}
					data[idx] = v;
				}
			}
		}
		node->AddFrame(frame);
	}

	void createNode(int id)
	{
		if (g_graph == nullptr || g_out == nullptr) return;
		int rate = 48000, ch = 2;
		{
			std::lock_guard<std::mutex> lk(g_lock);
			auto it = g_streams.find(id);
			if (it == g_streams.end() || it->second.node != nullptr) return;
			rate = it->second.rate; ch = it->second.channels;
		}
		AudioFrameInputNode^ node = nullptr;
		try
		{
			Windows::Media::MediaProperties::AudioEncodingProperties^ p =
				Windows::Media::MediaProperties::AudioEncodingProperties::CreatePcm((unsigned)rate, (unsigned)ch, 32);
			p->Subtype = "Float";
			node = g_graph->CreateFrameInputNode(p);
			node->AddOutgoingConnection(g_out);
			node->QuantumStarted += ref new Windows::Foundation::TypedEventHandler<AudioFrameInputNode^, FrameInputNodeQuantumStartedEventArgs^>(
				[id](AudioFrameInputNode^ sender, FrameInputNodeQuantumStartedEventArgs^ args)
			{
				feed(id, sender, (unsigned)args->RequiredSamples);
			});
			node->Start();
		}
		catch (...) { return; }
		std::lock_guard<std::mutex> lk(g_lock);
		auto it = g_streams.find(id);
		if (it != g_streams.end()) it->second.node = node;
		else { try { node->Stop(); } catch (...) {} }
	}

	void startGraph()
	{
		{
			std::lock_guard<std::mutex> lk(g_lock);
			if (g_ready || g_starting) return;
			g_starting = true;
		}
		AudioGraphSettings^ settings = ref new AudioGraphSettings(Windows::Media::Render::AudioRenderCategory::Media);
		concurrency::create_task(AudioGraph::CreateAsync(settings)).then([](CreateAudioGraphResult^ r)
		{
			if (r->Status != AudioGraphCreationStatus::Success) throw ref new Platform::Exception(E_FAIL, "graph");
			g_graph = r->Graph;
			return concurrency::create_task(g_graph->CreateDeviceOutputNodeAsync());
		}).then([](CreateAudioDeviceOutputNodeResult^ r)
		{
			if (r->Status != AudioDeviceNodeCreationStatus::Success) throw ref new Platform::Exception(E_FAIL, "out");
			g_out = r->DeviceOutputNode;
			g_graph->Start();
			std::vector<int> ids;
			{
				std::lock_guard<std::mutex> lk(g_lock);
				g_ready = true; g_starting = false;
				for (auto& kv : g_streams) ids.push_back(kv.first);
			}
			for (size_t i = 0; i < ids.size(); ++i) createNode(ids[i]);
		}).then([](concurrency::task<void> t)
		{
			try { t.get(); } catch (...) {}
			std::lock_guard<std::mutex> lk(g_lock);
			g_starting = false;
		});
	}
}

int b16PcmOpen(int rate, int channels)
{
	if (rate <= 0 || channels < 1 || channels > 2) return 0;
	int id;
	bool ready;
	{
		std::lock_guard<std::mutex> lk(g_lock);
		id = g_nextId++;
		Stream& s = g_streams[id];
		s.rate = rate; s.channels = channels;
		ready = g_ready;
	}
	if (ready) createNode(id); else startGraph();
	return id;
}

void b16PcmClose(int id)
{
	AudioFrameInputNode^ node = nullptr;
	{
		std::lock_guard<std::mutex> lk(g_lock);
		auto it = g_streams.find(id);
		if (it == g_streams.end()) return;
		node = it->second.node;
		g_streams.erase(it);
	}
	if (node != nullptr) { try { node->Stop(); } catch (...) {} }
}

void b16PcmPush(int id, const short* pcm, int frames)
{
	if (!pcm || frames <= 0) return;
	std::lock_guard<std::mutex> lk(g_lock);
	auto it = g_streams.find(id);
	if (it == g_streams.end()) return;
	Stream& s = it->second;
	size_t maxSamples = (size_t)s.rate * s.channels * 2;
	if (s.q.size() > maxSamples) return;
	s.q.insert(s.q.end(), pcm, pcm + (size_t)frames * s.channels);
}

void b16PcmFlush(int id)
{
	std::lock_guard<std::mutex> lk(g_lock);
	auto it = g_streams.find(id);
	if (it != g_streams.end()) it->second.q.clear();
}

void b16PcmSetState(int id, bool playing, float volume)
{
	std::lock_guard<std::mutex> lk(g_lock);
	auto it = g_streams.find(id);
	if (it == g_streams.end()) return;
	it->second.playing = playing;
	if (volume < 0.f) volume = 0.f;
	if (volume > 4.f) volume = 4.f;
	it->second.volume = volume;
}
