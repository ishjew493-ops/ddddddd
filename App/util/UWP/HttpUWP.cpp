#ifdef RBX_PLATFORM_UWP

#include "stdafx.h"
#include "util/Http.h"
#include "util/standardout.h"
#include "StringConv.h"

#include <cctype>
#include <collection.h>
#include <ppltasks.h>
#include <wrl/client.h>
#include <windows.web.http.filters.h>
#include <windows.security.cryptography.h>
#include <windows.system.threading.h>

using namespace Windows::Web::Http;
using namespace Windows::Web::Http::Filters;
using namespace Windows::Web::Http::Headers;
using namespace Windows::Storage::Streams;
using namespace Windows::Security::Cryptography;
using namespace Windows::Foundation;
using namespace Windows::System::Threading;
using namespace Platform;
using namespace concurrency;

namespace RBX
{
	static std::string toUtf8(Platform::String^ s)
	{
		if (s == nullptr || s->IsEmpty())
			return std::string();
		std::wstring ws(s->Data());
		return RBX::utf8_encode(ws);
	}

	static bool waitForTaskWithTimeout(task<void> requestTask, int timeoutMillis, const std::string& what)
	{
		if (timeoutMillis <= 0)
		{
			requestTask.wait();
			return true;
		}

		task_completion_event<void> deadline;
		TimeSpan delay;
		delay.Duration = static_cast<LONGLONG>(timeoutMillis) * 10000;

		ThreadPoolTimer^ timer = ThreadPoolTimer::CreateTimer(
			ref new TimerElapsedHandler([deadline](ThreadPoolTimer^ t) {
				try { deadline.set(); }
				catch (...) { /* timer may already have been cancelled */ }
			}),
			delay);

		try
		{
			(requestTask || task<void>(deadline)).wait();
			timer->Cancel();
		}
		catch (...)
		{
			timer->Cancel();
			throw;
		}

		if (!requestTask.is_done())
		{
			throw RBX::runtime_error("UWP HTTP: %s timed out after %d ms", what.c_str(), timeoutMillis);
		}
		return true;
	}

	static std::string contentEncodingToString(HttpContentCodingHeaderValueCollection^ encodings)
	{
		std::string result;
		if (encodings != nullptr)
		{
			for each (HttpContentCodingHeaderValue^ coding in encodings)
			{
				if (!result.empty())
					result += ", ";
				result += toUtf8(coding->ContentCoding);
			}
		}
		return result.empty() ? "<none>" : result;
	}


	static bool sendRequest(const HttpAux::AdditionalHeaders& headers, HttpMethod^ method, const std::string& url,
		const std::string& body, std::string& out, unsigned int& status)
	{
		std::string csrf;
		for (int attempt = 0; attempt < 2; ++attempt)
		{
			HttpBaseProtocolFilter^ filter = ref new HttpBaseProtocolFilter();
			filter->AutomaticDecompression = false;
			HttpClient^ client = ref new HttpClient(filter);

			std::wstring uaW(Http::rbxUserAgent.begin(), Http::rbxUserAgent.end());
			client->DefaultRequestHeaders->UserAgent->ParseAdd(ref new String(uaW.c_str()));
			client->DefaultRequestHeaders->TryAppendWithoutValidation("Accept-Encoding", "identity");

			for (HttpAux::AdditionalHeaders::const_iterator it = headers.begin(); it != headers.end(); ++it)
			{
				std::wstring k(it->first.begin(), it->first.end());
				std::wstring v(it->second.begin(), it->second.end());
				client->DefaultRequestHeaders->TryAppendWithoutValidation(ref new String(k.c_str()), ref new String(v.c_str()));
			}
			if (!csrf.empty())
			{
				std::wstring t(csrf.begin(), csrf.end());
				client->DefaultRequestHeaders->TryAppendWithoutValidation("X-CSRF-TOKEN", ref new String(t.c_str()));
			}

			std::wstring urlW(url.begin(), url.end());
			HttpRequestMessage^ request = ref new HttpRequestMessage(method, ref new Uri(ref new String(urlW.c_str())));
			if (!body.empty())
			{
				std::wstring bodyW(body.begin(), body.end());
				request->Content = ref new HttpStringContent(ref new String(bodyW.c_str()), Windows::Storage::Streams::UnicodeEncoding::Utf8, "application/json");
			}

			HttpResponseMessage^ response = create_task(client->SendRequestAsync(request)).get();
			status = static_cast<unsigned int>(response->StatusCode);
			out = toUtf8(create_task(response->Content->ReadAsStringAsync()).get());

			if (status == 403 && attempt == 0 && response->Headers->HasKey("x-csrf-token"))
			{
				csrf = toUtf8(response->Headers->Lookup("x-csrf-token"));
				if (!csrf.empty())
					continue;
			}
			return status >= 200 && status < 300;
		}
		return false;
	}

	static std::string queryValue(const std::string& url, const std::string& key)
	{
		std::string lower = url;
		std::string lowerKey = key;
		for (size_t i = 0; i < lower.size(); ++i) lower[i] = (char)tolower((unsigned char)lower[i]);
		for (size_t i = 0; i < lowerKey.size(); ++i) lowerKey[i] = (char)tolower((unsigned char)lowerKey[i]);
		size_t p = lower.find(lowerKey + "=");
		if (p == std::string::npos)
			return std::string();
		p += lowerKey.size() + 1;
		size_t e = url.find('&', p);
		return url.substr(p, e == std::string::npos ? std::string::npos : e - p);
	}

	static bool voteOrFavorite(const HttpAux::AdditionalHeaders& headers, const std::string& url, std::string& response)
	{
		const bool favorite = url.find("/favorite/toggle") != std::string::npos;
		const size_t hostEnd = url.find('/', url.find("://") + 3);
		std::string origin = url.substr(0, hostEnd);
		const size_t www = origin.find("://www.");
		if (www != std::string::npos)
			origin.erase(www + 3, 4);
		const std::string base = origin + "/apisite/games/v1/games/";

		std::string placeId = queryValue(url, favorite ? "assetID" : "assetId");
		if (placeId.empty())
			return false;
		std::string text;
		unsigned int status = 0;
		if (!sendRequest(headers, HttpMethod::Get, base + "multiget-place-details?placeIds=" + placeId, std::string(), text, status))
			return false;
		size_t u = text.find("\"universeId\"");
		if (u == std::string::npos)
			return false;
		u = text.find(':', u);
		while (u != std::string::npos && ++u < text.size() && text[u] == ' ') {}
		size_t ue = u;
		while (ue < text.size() && isdigit((unsigned char)text[ue])) ++ue;
		const std::string universeId = text.substr(u, ue - u);
		if (universeId.empty())
			return false;

		if (favorite)
		{
			bool current = false;
			if (sendRequest(headers, HttpMethod::Get, base + universeId + "/favorites", std::string(), text, status))
				current = text.find("\"isFavorited\":true") != std::string::npos || text.find("\"isFavorited\": true") != std::string::npos;
			const std::string body = std::string("{\"isFavorited\":") + (current ? "false" : "true") + "}";
			if (!sendRequest(headers, HttpMethod::Post, base + universeId + "/favorites", body, text, status))
				return false;
		}
		else
		{
			const std::string vote = queryValue(url, "vote");
			const std::string body = std::string("{\"vote\":") + (vote == "true" ? "true" : "false") + "}";
			if (!sendRequest(headers, HttpMethod::Patch, base + universeId + "/user-votes", body, text, status))
				return false;
		}

		response = "{\"success\":true}";
		return true;
	}

	void Http::httpGetPostUWP(bool isPost, std::istream& dataStream, const std::string& contentType, bool compressData,
		const HttpAux::AdditionalHeaders& additionalHeaders, bool externalRequest, HttpCache::Policy cachePolicy, std::string& response)
	{
		if (isPost && (Http::url.find("/favorite/toggle") != std::string::npos || Http::url.find("/voting/vote") != std::string::npos))
		{
			try
			{
				if (voteOrFavorite(additionalHeaders, Http::url, response))
					return;
			}
			catch (Platform::Exception^)
			{
			}
			catch (...) { }
			throw RBX::http_status_error(500, "vote or favorite failed");
		}

		try
		{

			HttpBaseProtocolFilter^ filter = ref new HttpBaseProtocolFilter();
			filter->AutomaticDecompression = false;

			HttpClient^ httpClient = ref new HttpClient(filter);

			std::wstring userAgentW(Http::rbxUserAgent.begin(), Http::rbxUserAgent.end());
			httpClient->DefaultRequestHeaders->UserAgent->ParseAdd(ref new String(userAgentW.c_str()));

			httpClient->DefaultRequestHeaders->TryAppendWithoutValidation("Accept-Encoding", "identity");

			for (HttpAux::AdditionalHeaders::const_iterator it = additionalHeaders.begin(); it != additionalHeaders.end(); ++it)
			{
				std::wstring keyW(it->first.begin(), it->first.end());
				std::wstring valueW(it->second.begin(), it->second.end());
				httpClient->DefaultRequestHeaders->Append(ref new String(keyW.c_str()), ref new String(valueW.c_str()));
			}

			bool useDelete = false;
			std::string requestUrl = Http::url;
			if (isPost)
			{
				const std::string tag = "b16method=DELETE";
				const size_t at = requestUrl.find(tag);
				if (at != std::string::npos)
				{
					useDelete = true;
					size_t start = at;
					if (start > 0 && (requestUrl[start - 1] == '?' || requestUrl[start - 1] == '&'))
						--start;
					requestUrl.erase(start, at + tag.size() - start);
				}
			}

			std::wstring urlW(requestUrl.begin(), requestUrl.end());
			Uri^ uri = ref new Uri(ref new String(urlW.c_str()));

			HttpRequestMessage^ request;

			if (useDelete)
			{
				request = ref new HttpRequestMessage(HttpMethod::Delete, uri);
			}
			else if (isPost)
			{
				request = ref new HttpRequestMessage(HttpMethod::Post, uri);

				std::string postData;
				dataStream.seekg(0, std::ios::end);
				size_t length = dataStream.tellg();
				dataStream.seekg(0, std::ios::beg);
				postData.resize(length);
				dataStream.read(&postData[0], length);

				std::wstring postDataW(postData.begin(), postData.end());
				request->Content = ref new HttpStringContent(ref new String(postDataW.c_str()));
				if (!contentType.empty())
				{
					std::wstring contentTypeW(contentType.begin(), contentType.end());
					request->Content->Headers->ContentType = ref new HttpMediaTypeHeaderValue(ref new String(contentTypeW.c_str()));
				}
			}
			else
			{
				request = ref new HttpRequestMessage(HttpMethod::Get, uri);
			}

			if (doNotUseCachedResponse)
			{
				request->Headers->TryAppendWithoutValidation("Cache-Control", "no-cache, no-store");
			}


			auto requestTask = create_task(httpClient->SendRequestAsync(request));
			auto requestGuard = requestTask.then([](task<HttpResponseMessage^> responseTask) {
				try { responseTask.get(); } catch (...) { }
			});
			waitForTaskWithTimeout(requestGuard, responseTimeoutMillis, "request send");

			HttpResponseMessage^ httpResponse = requestTask.get();

			unsigned int statusCode = static_cast<unsigned int>(httpResponse->StatusCode);

			auto contentTask = create_task(httpResponse->Content->ReadAsBufferAsync());
			auto contentGuard = contentTask.then([](task<IBuffer^> bodyTask) {
				try { bodyTask.get(); } catch (...) { }
			});
			waitForTaskWithTimeout(contentGuard, responseTimeoutMillis, "body read");

			IBuffer^ buffer = contentTask.get();
			if (buffer != nullptr && buffer->Length > 0)
			{
				Platform::Array<unsigned char>^ bytes = nullptr;
				Windows::Security::Cryptography::CryptographicBuffer::CopyToByteArray(buffer, &bytes);
				if (bytes != nullptr && bytes->Length > 0)
					response.assign(reinterpret_cast<const char*>(bytes->Data), bytes->Length);
			}

			if (statusCode < 200 || statusCode > 299 || statusCode == 202)
			{
				std::string reason = "";
				if (httpResponse->ReasonPhrase != nullptr)
				{
					std::wstring wReason(httpResponse->ReasonPhrase->Data());
					reason.assign(wReason.begin(), wReason.end());
				}
				throw RBX::http_status_error(statusCode, reason);
			}
		}
		catch (const http_status_error&)
		{
			throw;
		}
		catch (Platform::Exception^ ex)
		{
			std::wstring wMsg(ex->Message->Data());
			std::string msg(wMsg.begin(), wMsg.end());
			throw RBX::runtime_error("UWP HTTP error: %s (HRESULT: 0x%08X)", msg.c_str(), ex->HResult);
		}
		catch (const std::exception&)
		{
			throw;
		}
		catch (...)
		{
			throw RBX::runtime_error("Unknown UWP HTTP error");
		}
	}
}

#endif // RBX_PLATFORM_UWP
