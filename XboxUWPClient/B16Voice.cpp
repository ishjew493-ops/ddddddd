#include "stdafx.h"
#include "FileLog.h"

#include <mutex>
#include <map>
#include <deque>
#include <vector>
#include <string>
#include <math.h>
#include <Unknwn.h>
#include <wrl.h>
#include <ppltasks.h>

bool b16VoiceSendPacket(const unsigned char* data, int len);

MIDL_INTERFACE("5B0D3235-4DBA-4D44-865E-8F1D0E4FD04D")
IB16MemoryBufferByteAccess : IUnknown
{
	virtual HRESULT STDMETHODCALLTYPE GetBuffer(BYTE** value, UINT32* capacity) = 0;
};

namespace
{
	using namespace Windows::Media::Audio;

	const int kVoiceRate = 16000;
	const int kFrameSamples = 320;
	const int kFrameBytes = 163;

	const int kStepTable[89] = {
		7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767 };
	const int kIndexTable[16] = { -1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8 };

	struct AdpcmState { int pred; int index; AdpcmState() : pred(0), index(0) {} };

	inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

	unsigned char encodeSample(AdpcmState& st, int sample)
	{
		int step = kStepTable[st.index];
		int diff = sample - st.pred;
		unsigned char code = 0;
		if (diff < 0) { code = 8; diff = -diff; }
		int delta = step >> 3;
		if (diff >= step) { code |= 4; diff -= step; delta += step; }
		step >>= 1;
		if (diff >= step) { code |= 2; diff -= step; delta += step; }
		step >>= 1;
		if (diff >= step) { code |= 1; delta += step; }
		if (code & 8) st.pred -= delta; else st.pred += delta;
		st.pred = clampi(st.pred, -32768, 32767);
		st.index = clampi(st.index + kIndexTable[code], 0, 88);
		return code;
	}

	int decodeSample(AdpcmState& st, unsigned char code)
	{
		int step = kStepTable[st.index];
		int delta = step >> 3;
		if (code & 4) delta += step;
		if (code & 2) delta += step >> 1;
		if (code & 1) delta += step >> 2;
		if (code & 8) st.pred -= delta; else st.pred += delta;
		st.pred = clampi(st.pred, -32768, 32767);
		st.index = clampi(st.index + kIndexTable[code], 0, 88);
		return st.pred;
	}

	void encodeFrame(AdpcmState& st, const short* pcm, unsigned char* out)
	{
		out[0] = (unsigned char)(st.pred & 0xff);
		out[1] = (unsigned char)((st.pred >> 8) & 0xff);
		out[2] = (unsigned char)st.index;
		for (int i = 0; i < kFrameSamples; i += 2)
		{
			unsigned char lo = encodeSample(st, pcm[i]);
			unsigned char hi = encodeSample(st, pcm[i + 1]);
			out[3 + i / 2] = (unsigned char)(lo | (hi << 4));
		}
	}

	void decodeFrame(const unsigned char* in, short* pcm)
	{
		AdpcmState st;
		st.pred = (short)(in[0] | (in[1] << 8));
		st.index = clampi(in[2], 0, 88);
		for (int i = 0; i < kFrameSamples / 2; ++i)
		{
			unsigned char b = in[3 + i];
			pcm[i * 2] = (short)decodeSample(st, b & 0x0f);
			pcm[i * 2 + 1] = (short)decodeSample(st, b >> 4);
		}
	}

	struct Speaker
	{
		AudioFrameInputNode^ node;
		std::deque<float> samples;
		double lastHeard;
		float gain;
		float peak;
		unsigned long long peakTick;
		Speaker() : lastHeard(0), gain(1.0f), peak(0.0f), peakTick(0) {}
	};

	std::mutex g_lock;
	AudioGraph^ g_graph = nullptr;
	AudioDeviceOutputNode^ g_out = nullptr;
	AudioDeviceInputNode^ g_in = nullptr;
	AudioFrameOutputNode^ g_cap = nullptr;
	bool g_starting = false;
	bool g_ready = false;
	bool g_micOn = false;
	int g_userId = 0;
	unsigned g_graphRate = 48000;
	unsigned g_graphChannels = 2;
	std::map<int, Speaker> g_speakers;
	std::deque<float> g_micQueue;
	double g_resPhase = 0.0;
	AdpcmState g_encState;
	float g_micPeak = 0.0f;
	unsigned long long g_micPeakTick = 0;

	bool getFloatBuffer(Windows::Media::AudioBuffer^ buf, Windows::Foundation::IMemoryBufferReference^& ref, float*& data, unsigned& count)
	{
		ref = buf->CreateReference();
		Microsoft::WRL::ComPtr<IInspectable> insp(reinterpret_cast<IInspectable*>(ref));
		Microsoft::WRL::ComPtr<IB16MemoryBufferByteAccess> access;
		if (FAILED(insp.As(&access))) return false;
		BYTE* bytes = nullptr; UINT32 cap = 0;
		if (FAILED(access->GetBuffer(&bytes, &cap))) return false;
		data = reinterpret_cast<float*>(bytes);
		count = cap / sizeof(float);
		return true;
	}

	void sendFrames(const std::vector<std::vector<unsigned char> >& frames)
	{
		size_t i = 0;
		while (i < frames.size())
		{
			size_t n = frames.size() - i; if (n > 8) n = 8;
			std::vector<unsigned char> pkt(8 + n * kFrameBytes);
			pkt[0] = 0x97;
			pkt[1] = (unsigned char)((g_userId >> 24) & 0xff);
			pkt[2] = (unsigned char)((g_userId >> 16) & 0xff);
			pkt[3] = (unsigned char)((g_userId >> 8) & 0xff);
			pkt[4] = (unsigned char)(g_userId & 0xff);
			pkt[5] = 0; pkt[6] = 0;
			pkt[7] = (unsigned char)n;
			for (size_t k = 0; k < n; ++k)
				memcpy(&pkt[8 + k * kFrameBytes], &frames[i + k][0], kFrameBytes);
			b16VoiceSendPacket(&pkt[0], (int)pkt.size());
			i += n;
		}
	}

	void onGraphQuantum()
	{
		AudioFrameOutputNode^ cap = nullptr;
		{
			std::lock_guard<std::mutex> lk(g_lock);
			cap = g_cap;
			if (!g_micOn) cap = nullptr;
		}
		if (cap == nullptr) return;

		Windows::Media::AudioFrame^ frame = cap->GetFrame();
		if (frame == nullptr) return;
		Windows::Media::AudioBuffer^ buf = frame->LockBuffer(Windows::Media::AudioBufferAccessMode::Read);
		Windows::Foundation::IMemoryBufferReference^ ref;
		float* data = nullptr; unsigned count = 0;
		if (!getFloatBuffer(buf, ref, data, count)) return;

		std::vector<std::vector<unsigned char> > out;
		{
			std::lock_guard<std::mutex> lk(g_lock);
			unsigned ch = g_graphChannels ? g_graphChannels : 1;
			double step = (double)g_graphRate / (double)kVoiceRate;
			unsigned frames = count / ch;
			{
				float pk = 0.f;
				for (unsigned i = 0; i < count; ++i) { float a = data[i] < 0 ? -data[i] : data[i]; if (a > pk) pk = a; }
				g_micPeak = pk; g_micPeakTick = GetTickCount64();
			}
			while (g_resPhase < frames)
			{
				unsigned idx = (unsigned)g_resPhase;
				float s = 0; for (unsigned c = 0; c < ch; ++c) s += data[idx * ch + c];
				g_micQueue.push_back(s / ch);
				g_resPhase += step;
			}
			g_resPhase -= frames;

			while (g_micQueue.size() >= (size_t)kFrameSamples)
			{
				short pcm[kFrameSamples];
				for (int i = 0; i < kFrameSamples; ++i)
				{
					float v = g_micQueue.front() * 32767.0f * 1.5f; g_micQueue.pop_front();
					pcm[i] = (short)clampi((int)v, -32768, 32767);
				}
				std::vector<unsigned char> fr(kFrameBytes);
				encodeFrame(g_encState, pcm, &fr[0]);
				out.push_back(fr);
			}
		}
		if (!out.empty()) sendFrames(out);
	}

	const float kSpeakerBoost = 3.0f;
	const unsigned kNodeChannels = 2;
	const unsigned kNodeRate = 48000;

	void feedSpeaker(int userId, AudioFrameInputNode^ node, unsigned required)
	{
		if (required == 0) return;
		const unsigned ch = kNodeChannels;
		double step = (double)kVoiceRate / (double)kNodeRate;

		Windows::Media::AudioFrame^ frame = ref new Windows::Media::AudioFrame(required * ch * sizeof(float));
		{
			Windows::Media::AudioBuffer^ buf = frame->LockBuffer(Windows::Media::AudioBufferAccessMode::Write);
			Windows::Foundation::IMemoryBufferReference^ ref;
			float* data = nullptr; unsigned count = 0;
			if (!getFloatBuffer(buf, ref, data, count)) return;
			std::lock_guard<std::mutex> lk(g_lock);
			auto it = g_speakers.find(userId);
			std::deque<float>* q = (it != g_speakers.end()) ? &it->second.samples : nullptr;
			static std::map<int, double> phase;
			double& ph = phase[userId];
			for (unsigned i = 0; i < required && (i * ch + ch) <= count; ++i)
			{
				float s = 0.f;
				if (q && q->size() > 2)
				{
					s = (*q)[0];
					ph += step;
					while (ph >= 1.0 && !q->empty()) { q->pop_front(); ph -= 1.0; }
				}
				if (it != g_speakers.end()) s *= it->second.gain;
				s *= kSpeakerBoost;
				if (s > 1.0f) s = 1.0f; else if (s < -1.0f) s = -1.0f;
				for (unsigned c = 0; c < ch; ++c) data[i * ch + c] = s;
			}
		}
		node->AddFrame(frame);
	}

	void addSpeakerNode(int userId)
	{
		if (g_graph == nullptr || g_out == nullptr) return;
		Windows::Media::MediaProperties::AudioEncodingProperties^ props = Windows::Media::MediaProperties::AudioEncodingProperties::CreatePcm(kNodeRate, kNodeChannels, 32);
		props->Subtype = "Float";
		AudioFrameInputNode^ node = g_graph->CreateFrameInputNode(props);
		node->AddOutgoingConnection(g_out);
		node->QuantumStarted += ref new Windows::Foundation::TypedEventHandler<AudioFrameInputNode^, FrameInputNodeQuantumStartedEventArgs^>(
			[userId](AudioFrameInputNode^ sender, FrameInputNodeQuantumStartedEventArgs^ args)
		{
			feedSpeaker(userId, sender, (unsigned)args->RequiredSamples);
		});
		node->Start();
		g_speakers[userId].node = node;
	}

	void startGraph()
	{
		return;
		{
			std::lock_guard<std::mutex> lk(g_lock);
			if (g_ready || g_starting) return;
			g_starting = true;
		}
		AudioGraphSettings^ settings = ref new AudioGraphSettings(Windows::Media::Render::AudioRenderCategory::GameMedia);
		concurrency::create_task(AudioGraph::CreateAsync(settings)).then([](CreateAudioGraphResult^ r)
		{
			if (r->Status != AudioGraphCreationStatus::Success) { FileLog::writef("[voice] graph create failed status=%d", (int)r->Status); throw ref new Platform::Exception(E_FAIL, "graph"); }
			g_graph = r->Graph;
			g_graphRate = g_graph->EncodingProperties->SampleRate;
			g_graphChannels = g_graph->EncodingProperties->ChannelCount;
			return concurrency::create_task(g_graph->CreateDeviceOutputNodeAsync());
		}).then([](CreateAudioDeviceOutputNodeResult^ r)
		{
			if (r->Status != AudioDeviceNodeCreationStatus::Success) { FileLog::writef("[voice] output node failed status=%d", (int)r->Status); throw ref new Platform::Exception(E_FAIL, "out"); }
			g_out = r->DeviceOutputNode;
			g_cap = g_graph->CreateFrameOutputNode();
			g_graph->QuantumStarted += ref new Windows::Foundation::TypedEventHandler<AudioGraph^, Platform::Object^>(
				[](AudioGraph^, Platform::Object^) { onGraphQuantum(); });
			concurrency::task_completion_event<CreateAudioDeviceInputNodeResult^> done;
			Windows::ApplicationModel::Core::CoreApplication::MainView->CoreWindow->Dispatcher->RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal,
				ref new Windows::UI::Core::DispatchedHandler([done]()
			{
				try
				{
					concurrency::create_task(g_graph->CreateDeviceInputNodeAsync(Windows::Media::Capture::MediaCategory::Communications)).then(
						[done](concurrency::task<CreateAudioDeviceInputNodeResult^> t)
					{
						try { done.set(t.get()); }
						catch (...) { done.set_exception(std::current_exception()); }
					});
				}
				catch (...) { done.set_exception(std::current_exception()); }
			}));
			return concurrency::create_task(done);
		}).then([](concurrency::task<CreateAudioDeviceInputNodeResult^> t)
		{
			try
			{
				CreateAudioDeviceInputNodeResult^ r = t.get();
				if (r->Status == AudioDeviceNodeCreationStatus::Success)
				{
					g_in = r->DeviceInputNode;
					g_in->AddOutgoingConnection(g_cap);
				}
			}
			catch (Platform::Exception^ ex) { FileLog::writef("[voice] input node exception hr=%08x", (unsigned)ex->HResult); }
			catch (...) { FileLog::write("[voice] input node exception"); }
			bool ok = (g_graph != nullptr && g_out != nullptr);
			if (ok) g_graph->Start();
			std::lock_guard<std::mutex> lk(g_lock);
			g_ready = ok; g_starting = false;
		}).then([](concurrency::task<void> t)
		{
			try { t.get(); } catch (...) { FileLog::write("[voice] graph start exception"); }
			std::lock_guard<std::mutex> lk(g_lock);
			g_starting = false;
		});
	}
}

bool b16VoiceToggle(int userId)
{
	return false;
	g_userId = userId;
	bool on;
	{
		std::lock_guard<std::mutex> lk(g_lock);
		g_micOn = !g_micOn;
		on = g_micOn;
		if (on) { g_micQueue.clear(); g_resPhase = 0.0; }
	}
	startGraph();
	return on;
}

void b16VoiceStop()
{
	std::lock_guard<std::mutex> lk(g_lock);
	g_micOn = false;
	g_micQueue.clear();
	g_resPhase = 0.0;
}

void b16VoiceReceive(const unsigned char* data, int len)
{
	return;
	if (len < 8 || data[0] != 0x97) return;
	int userId = (data[1] << 24) | (data[2] << 16) | (data[3] << 8) | data[4];
	int n = data[7];
	if (n < 1 || len < 8 + n * kFrameBytes)
	{
		int m = (len - 8) / kFrameBytes;
		if (m < 1) return;
		n = m;
	}

	startGraph();

	std::lock_guard<std::mutex> lk(g_lock);
	if (!g_ready) return;
	auto it = g_speakers.find(userId);
	if (it == g_speakers.end())
	{
		try { addSpeakerNode(userId); } catch (...) { FileLog::writef("[voice] addSpeakerNode failed user=%d", userId); return; }
		it = g_speakers.find(userId);
		if (it == g_speakers.end()) return;
	}
	Speaker& sp = it->second;
	for (int k = 0; k < n; ++k)
	{
		short pcm[kFrameSamples];
		decodeFrame(data + 8 + k * kFrameBytes, pcm);
		for (int i = 0; i < kFrameSamples; ++i)
		{
			float f = pcm[i] / 32768.0f;
			sp.samples.push_back(f);
			float a = f < 0 ? -f : f;
			if (a > sp.peak || GetTickCount64() - sp.peakTick > 150) { sp.peak = a; }
		}
		sp.peakTick = GetTickCount64();
	}
	while (sp.samples.size() > (size_t)(kVoiceRate / 2)) sp.samples.pop_front();
}

bool b16ShowKeyboard()
{
	try
	{
		auto w = Windows::ApplicationModel::Core::CoreApplication::MainView->CoreWindow;
		w->Dispatcher->RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal,
			ref new Windows::UI::Core::DispatchedHandler([]()
		{
			try { Windows::UI::ViewManagement::InputPane::GetForCurrentView()->TryShow(); } catch (...) {}
		}));
		return true;
	}
	catch (...) { return false; }
}

double b16VoiceGetLevel(int userId)
{
	std::lock_guard<std::mutex> lk(g_lock);
	unsigned long long now = GetTickCount64();
	if (userId == g_userId)
	{
		if (!g_micOn || now - g_micPeakTick > 300) return 0.0;
		double l = g_micPeak * 3.0; return l > 1.0 ? 1.0 : l;
	}
	auto it = g_speakers.find(userId);
	if (it == g_speakers.end()) return 0.0;
	if (now - it->second.peakTick > 300) return 0.0;
	double l = it->second.peak * 3.0 * it->second.gain;
	return l > 1.0 ? 1.0 : l;
}

void b16VoiceSetGain(int userId, double gain)
{
	std::lock_guard<std::mutex> lk(g_lock);
	if (gain < 0) gain = 0; if (gain > 1) gain = 1;
	g_speakers[userId].gain = (float)gain;
}
