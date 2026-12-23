#include <typeinfo>
#include <exception>
#include <signal.h>
#include <stdlib.h>
#include "stdafx.h"
#include "async.h"

#include "v8datamodel/GameSettings.h"
#include "V8DataModel/GameBasicSettings.h"

#include "FastLog.h"
#include "FileLog.h"
#include <exception>

using namespace Windows::Foundation;
using namespace Windows::ApplicationModel;
using namespace Windows::ApplicationModel::Core;
using namespace Windows::ApplicationModel::Activation;
using namespace Windows::UI::Core;

using namespace Concurrency;

extern void dprintf( const char* fmt, ... );
extern void UwpHooks_SetCoreWindow(Windows::UI::Core::CoreWindow^);

FASTFLAGVARIABLE(ForceRetail, true);
FASTFLAGVARIABLE(VerboseUwpLogging, true);

ref class ViewProvider sealed : public Windows::ApplicationModel::Core::IFrameworkView
{
public:
    ViewProvider();
	virtual void Initialize(Windows::ApplicationModel::Core::CoreApplicationView^ applicationView );
	virtual void SetWindow(Windows::UI::Core::CoreWindow^ wnd);
	virtual void Load( _In_ Platform::String^ entryPoint );
	virtual void Run();
	virtual void Uninitialize();

protected:
	// Event Handlers
	void OnActivated(Windows::ApplicationModel::Core::CoreApplicationView^ applicationView, Windows::ApplicationModel::Activation::IActivatedEventArgs^ args);
	void OnExiting(Platform::Object^ sender, Platform::Object^ args);
	void OnSuspending(Platform::Object^ sender, Windows::ApplicationModel::SuspendingEventArgs^ args);
	void OnResuming(Platform::Object^ sender, Platform::Object^ args);
	void OnWindowClosed(Windows::UI::Core::CoreWindow^ sender, Windows::UI::Core::CoreWindowEventArgs^ args);

private:
	XboxPlatform* plt;
};

ref class ViewProviderFactory sealed : Windows::ApplicationModel::Core::IFrameworkViewSource 
{
public:
	ViewProviderFactory() {}
	virtual Windows::ApplicationModel::Core::IFrameworkView^ CreateView() { return ref new ViewProvider; }

};


//////////////////////////////////////////////////////////////////////////

namespace
{

	void* moduleBase(void* addr)
	{
		MEMORY_BASIC_INFORMATION mbi;
		if (VirtualQuery(addr, &mbi, sizeof(mbi)) >= sizeof(mbi)) return mbi.AllocationBase;
		return NULL;
	}

	void logStack(const char* why)
	{
		void* frames[48];
		USHORT n = CaptureStackBackTrace(0, 48, frames, NULL);
		FileLog::writef("CRASH stack (%s), %u frames:", why, (unsigned)n);
		for (USHORT i = 0; i < n; ++i)
		{
			char* mod = (char*)moduleBase(frames[i]);
			FileLog::writef("  #%u base=%p +0x%llx (%p)", (unsigned)i, mod, (unsigned long long)((char*)frames[i] - mod), frames[i]);
		}
	}

	LONG WINAPI logUnhandledException(EXCEPTION_POINTERS* info)
	{
		if (info && info->ExceptionRecord)
		{
			EXCEPTION_RECORD* r = info->ExceptionRecord;
			FileLog::writef("CRASH unhandled exception code=0x%08x addr=%p flags=0x%x params=%u [%p %p]",
				(unsigned)r->ExceptionCode, r->ExceptionAddress, (unsigned)r->ExceptionFlags, (unsigned)r->NumberParameters,
				r->NumberParameters > 0 ? (void*)r->ExceptionInformation[0] : NULL,
				r->NumberParameters > 1 ? (void*)r->ExceptionInformation[1] : NULL);
			char* mod = (char*)moduleBase(r->ExceptionAddress);
			FileLog::writef("CRASH fault module base=%p offset=+0x%llx", mod, (unsigned long long)((char*)r->ExceptionAddress - mod));
			wchar_t wname[260] = {};
			if (mod && GetModuleFileNameW((HMODULE)mod, wname, 260))
			{
				char name[260] = {};
				WideCharToMultiByte(CP_UTF8, 0, wname, -1, name, sizeof(name) - 1, NULL, NULL);
				FileLog::writef("CRASH fault module name=%s", name);
			}
		}
		logStack("exception");
		return EXCEPTION_EXECUTE_HANDLER;
	}

	void logCurrentException()
	{
		std::exception_ptr ep = std::current_exception();
		if (!ep) { FileLog::write("CRASH no active exception"); return; }
		try { std::rethrow_exception(ep); }
		catch (const std::exception& e) { FileLog::writef("CRASH exception type=%s what=%s", typeid(e).name(), e.what()); }
		catch (Platform::Exception^ e) { FileLog::writef("CRASH WinRT exception hr=0x%08x", (unsigned)e->HResult); }
		catch (...) { FileLog::write("CRASH unknown exception type"); }
	}

	void logOnTerminate()
	{
		FileLog::write("CRASH std::terminate called");
		logCurrentException();
		logStack("terminate");
		abort();
	}

	void onAbortSignal(int)
	{
		FileLog::write("CRASH abort() called");
		logCurrentException();
		logStack("abort");
	}

	void onInvalidParameter(const wchar_t* expr, const wchar_t* func, const wchar_t* file, unsigned line, uintptr_t)
	{
		FileLog::writef("CRASH CRT invalid parameter line=%u", line);
		logStack("invalid parameter");
	}
}

///////////////////////////
ViewProvider::ViewProvider()
{	
}

void ViewProvider::Initialize(CoreApplicationView^ applicationView)
{
	applicationView->Activated += ref new TypedEventHandler<CoreApplicationView^, IActivatedEventArgs^>(this, &ViewProvider::OnActivated);
	CoreApplication::Exiting += ref new EventHandler<Platform::Object^>(this, &ViewProvider::OnExiting);
	CoreApplication::Suspending += ref new EventHandler<SuspendingEventArgs^>(this, &ViewProvider::OnSuspending);
	CoreApplication::Resuming += ref new EventHandler<Platform::Object^>(this, &ViewProvider::OnResuming);
}

void ViewProvider::SetWindow(Windows::UI::Core::CoreWindow^ wnd)
{
	UwpHooks_SetCoreWindow(wnd);
	plt = new XboxPlatform();
	plt->attachKeyboardMouse(wnd);
}

void ViewProvider::Run()
{
	if (auto wnd = CoreWindow::GetForCurrentThread())
	{
		if (wnd->Visible == false)
		{
			wnd->Activate();
		}
	}

	ULONGLONG lastFastLogDump = GetTickCount64();

    while (true)
    {
		Windows::UI::Core::CoreWindow::GetForCurrentThread()->Dispatcher->ProcessEvents( Windows::UI::Core::CoreProcessEventsOption::ProcessAllIfPresent );
        plt->tick();
    }
}

// The purpose of this method is to get the application entry point.
void ViewProvider::Load(Platform::String^ entryPoint)
{
}

void ViewProvider::Uninitialize()
{
    delete plt;
}

// Called when the application is activated.
void ViewProvider::OnActivated(CoreApplicationView^ applicationView, IActivatedEventArgs^ args)
{
	if (args->Kind == Windows::ApplicationModel::Activation::ActivationKind::Protocol)
	{
		// Tell the game object we had a protocol activation so it can setup state appropriately.
		plt->onProtocolActivated(
			static_cast<IProtocolActivatedEventArgs^>(args)
			);
	}
	CoreWindow::GetForCurrentThread()->Activate();
}

void ViewProvider::OnExiting(Platform::Object^ sender, Platform::Object^ args)
{
	RBX::GlobalBasicSettings::singleton()->saveState();
	RBX::GlobalAdvancedSettings::singleton()->saveState();
}

// Called when the application is suspending.
void ViewProvider::OnSuspending(Platform::Object^ sender, SuspendingEventArgs^ args)
{
	dprintf("Suspending...\n");
    try
    {
	// running -> constrained (formerly OnResourceAvailabilityChanged)
	dprintf("entering constrained state\n");
	plt->xbEventPlayerSessionPause();
	plt->stopEventHandlers();

	plt->xbEventPlayerSessionEnd();

	// this needs to be the last thing we do on suspend
	plt->suspendViewXbox();
}
    catch(Platform::Exception ^ex)
    {
        dprintf("Suspending view failed 0x%x\n", ex->HResult);
    }
}

// Called when the application is resuming from suspended.
void ViewProvider::OnResuming(Platform::Object^ sender, Platform::Object^ args)
{
    try
    {
	// this needs to be the first thing we do on resume
	plt->resumeViewXbox();

	// Note: that resume changes the suspend state to constrained state
	//		 then changes the constrained state to running state
	dprintf("Resuming...\n");

	// constrained -> running (formerly OnResourceAvailabilityChanged)
	if( plt->xboxLiveContext )
	{
		dprintf("leaving constrained state\n");

		plt->startEventHandlers();
		plt->xbEventPlayerSessionResume();
	}

	if(	plt->currentUser && plt->xboxLiveContext && plt->currentUser->XboxUserId)	
	{
		if(plt->currentUser->IsSignedIn)
		{
			for(auto controller : Windows::Gaming::Input::Gamepad::Gamepads)
			{
				if (controller == plt->currentController)
				{
					// normal resume
					plt->xbEventPlayerSessionStart();
					plt->onNormalResume();
					return;
				}
			}
			plt->returnToEngagementScreen(RBX::ReturnToEngage_ControllerChange);
			return;
		}
		// if the current user is no longer signed in, what then?
        dprintf("resuming for absense of player\n");
        plt->returnToEngagementScreen(RBX::ReturnToEngage_SignOut);   
	}
    }
    catch(Platform::Exception ^ex)
    {
        dprintf("Resuming view failed 0x%x\n", ex->HResult);
    }
}


[Platform::MTAThread]
int main(Platform::Array< Platform::String^ >^) 
{
    try
    {
        Windows::Storage::ApplicationData^ appData = Windows::Storage::ApplicationData::Current;
        if (appData && appData->LocalFolder)
        {
            Platform::String^ localDir = appData->LocalFolder->Path;
            FileLog::init(localDir->Data(), L"b16.log");
        }
    }
    catch (...)
    {
    }

    SetUnhandledExceptionFilter(&logUnhandledException);
    std::set_terminate(&logOnTerminate);
    signal(SIGABRT, &onAbortSignal);
    _set_invalid_parameter_handler(&onInvalidParameter);

    RBX::StandardOut::singleton()->messageOut.connect( [](const RBX::StandardOutMessage& m) -> void { dprintf( "%s\n", m.message.c_str() ); } );

    Windows::ApplicationModel::Core::CoreApplication::Run( ref new ViewProviderFactory() );
}


extern int isRetail()
{
#ifdef _NOOPT
    return 0;
#else
    // let's hope the docs and the xbox dev forums are correct on this one
    // that the d:\ partition is "not available" on retail consoles
    static int x = 0 != _access("d:\\", 0);
    return x || FFlag::ForceRetail; // fflag is just in case if the d:\ drive is not enough, but the flag won't come in until the intro is initialized, so there might be some debug output happening
#endif
}


extern void dprintf( const char* fmt, ... )
{
    if( !FFlag::VerboseUwpLogging && isRetail() ) return;

    va_list va;
    va_start( va, fmt );
    char buffer[4096];
    vsnprintf( buffer, sizeof(buffer), fmt, va );
    va_end(va);
    OutputDebugStringA(buffer);
    FileLog::write(buffer);
}


