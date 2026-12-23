#include <map>
#include <functional>
#include "stdafx.h"
#include <algorithm>
#include <mutex>
#include <vector>
#include <fstream>
#include "XboxService.h"

#include <locale>
#include <ppltasks.h>
#include <collection.h>
#include <atomic>
#include <thread>
#include <chrono>

#include "async.h"

#include "xdpevents.h"
#include "XboxUtils.h"

#include "Marshaller.h"
#include "RenderJob.h"
#include "ControllerBuffer.h"
#include "UserTranslator.h"
#include "KeyboardProvider.h"

#include "rbx/Profiler.h"

#include "v8datamodel/Game.h"
#include "v8datamodel/PlatformService.h"
#include "v8datamodel/DataModel.h"
#include "v8datamodel/InputObject.h"
#include "v8datamodel/ContentProvider.h"
#include "v8datamodel/DataModel.h"
#include "v8datamodel/TimerService.h"
#include "v8datamodel/GuiService.h"
#include "v8datamodel/GuiBuilder.h"
#include "v8datamodel/GamepadService.h"
#include "v8datamodel/FastLogSettings.h"
#include "v8datamodel/GameSettings.h"
#include "V8DataModel/GameBasicSettings.h"
#include "v8datamodel/ModelInstance.h"

#include "v8xml/WebParser.h"

#include "GfxBase/ViewBase.h"
#include "GfxBase/RenderSettings.h"
#include "GfxBase/FrameRateManager.h"

#include "Network/Players.h"
#include "Network/Player.h"

#include "RenderSettingsItem.h"
#include "script/ScriptContext.h"
#include "util/ProtectedString.h"
#include "util/Statistics.h"

#include "g3d/g3dmath.h"

#include "Util/StandardOut.h"
#include "Util/SoundService.h"
#include "Util/HttpPlatformImpl.h"


FASTINTVARIABLE(CheckValidSessionInterval, 60)	 // validation check 
FASTINTVARIABLE(XboxFriendsPolling, 6)
FASTFLAGVARIABLE(UseNewCarouselInXboxApp, true)
FASTFLAGVARIABLE(XboxPlayMyPlace, true)
FASTFLAGVARIABLE(ConvertMyPlaceNameInXboxApp, true)

using namespace Windows::Gaming::Input;
    // Windows::Xbox::* namespaces do not exist in UWP; these using-directives were inert
    // (they only produced C3083) so they have been removed.

using namespace Windows::Foundation::Collections;
using namespace Windows::Foundation;
using namespace Windows::Networking::Connectivity;
using namespace Windows::ApplicationModel;
using namespace Windows::ApplicationModel::Core;
using namespace Windows::ApplicationModel::Activation;
using namespace Windows::UI::Core;
using namespace RBX;

using namespace Microsoft::Xbox::Services;
using namespace Microsoft::Xbox::Services::Presence;
using namespace Microsoft::Xbox::Services::Social;
using namespace Microsoft::Xbox::Services::Privacy;
using namespace Microsoft::Xbox::Services::Achievements;

using G3D::clamp;

extern std::string b16SiteDomain;
extern int gB16Robux;
extern void b16SetFriendOffline(int userId, bool offline);
extern int gB16Tickets;

#ifdef RBX_XBOX_SITETEST1
    const char* const kBaseUrl = "https://www.sitetest1.robloxlabs.com/";
    const std::string kApiUrl = "https://api.sitetest1.robloxlabs.com/";
#else
    std::string kBaseUrlStr = "http://www.better16.wtf/";
    const char* kBaseUrl = kBaseUrlStr.c_str();
    std::string kApiUrl = "http://www.better16.wtf";
#endif

//const char* const kBaseUrl = "https://www.sitetest3.robloxlabs.com/";
//const std::string kApiUrl = "https://api.sitetest3.robloxlabs.com/";

//const char* const kBaseUrl = "https://www.gametest5.robloxlabs.com/";
//const std::string kApiUrl  = "https://api.gametest5.robloxlabs.com/";

//const char* const kBaseUrl = "https://www.gametest2.robloxlabs.com/";
//const std::string kApiUrl = "https://api.gametest2.robloxlabs.com/";

//const char* const kBaseUrl = "https://www.sitetest2.robloxlabs.com/";
//const std::string kApiUrl = "https://api.sitetest2.robloxlabs.com/";

const std::string kInventoryEndpoint = "/xboxlive/get-inventory";
const std::string kConsumeInventoryEnpoint = "/xboxlive/consume-all";
const std::string kUserIdTranslatorEndpoint = "/xbox/translate";

const std::string kAuthEndpoint = "/mobileapi/userinfo";
static std::string authEndpoint() { return kAuthEndpoint; }
const std::string kXboxUserInfoEndpoint = "/mobileapi/userinfo";
static std::string userInfoEndpoint() { return kXboxUserInfoEndpoint; }

static std::string loginUrl() { return kApiUrl + "/mobileapi/login"; }
const std::string kUnlinkAccountEndpoint = "/xboxlive/disconnect";
const std::string kXboxSetRobloxUsernamePasswordEndpoint = "/xboxlive/set-roblox-username-password";
const std::string kHasLinkedAccountEndpoint = "/mobileapi/userinfo";
const std::string kHasSetUsernamePasswordEndpoint = "/mobileapi/userinfo";

// Set to false to require a provisioned Xbox Live title again.
static const bool LiveBypassed = true;

const std::string kBrowserTrackerCookieEndpoint = "/device/initialize";

const char* kIntroPlace = "rbxasset://ScaledWorldv4.7.rbxl"; // "rbxasset://ScaledWorldv3.rbxl"; // "rbxasset://particles7.rbxl";


#define TITLE_PARENT_ID L"c79323fd-00f8-462a-a97a-39a0eb61791e"
#define MAX_DETAILS_BATCH_ITEMS 10
FASTFLAG(Durango3DBackground)
FASTFLAG(TweenCallbacksDuringRenderStep)
DYNAMIC_FASTSTRING(HttpInfluxURL);
DYNAMIC_FASTFLAG(TextScaleDontWrapInWords)
DYNAMIC_FASTFLAG(UrlReconstructToAssetGame);
DYNAMIC_FASTFLAG(UrlReconstructToAssetGameSecure);


extern void dprintf( const char* fmt, ... );
extern int isRetail();

static void overrideFastFlags()
{
	FFlag::TweenCallbacksDuringRenderStep = true;
    DFString::HttpInfluxURL = "";
	DFFlag::TextScaleDontWrapInWords = false;
    DFFlag::UrlReconstructToAssetGame = true;
}
void enableVerboseXboxErrors(XboxLiveContext^ xboxLiveContext)
{
    if( isRetail() ) return;

	// Set this to print VERBOSE error statements

	// Set up debug tracing to the Output window in Visual Studio.
	xboxLiveContext->Settings->DiagnosticsTraceLevel = XboxServicesDiagnosticsTraceLevel::Verbose;

	// Set up debug tracing of the Xbox Live Services API traffic to the game UI.
	xboxLiveContext->Settings->EnableServiceCallRoutedEvents = true;
	xboxLiveContext->Settings->ServiceCallRouted += ref new Windows::Foundation::EventHandler<Microsoft::Xbox::Services::XboxServiceCallRoutedEventArgs^>(
		[=]( Platform::Object^, Microsoft::Xbox::Services::XboxServiceCallRoutedEventArgs^ args )
	{
		dprintf("[URL]: %s %s\n", ws2s(args->HttpMethod->Data()), ws2s(args->Url->AbsoluteUri->Data()));
		dprintf("[Response]: %s %s\n", ws2s(args->HttpStatus.ToString()->Data()),ws2s(args->ResponseBody->Data()));
	});

#if USE_XDK_2015_RTA
	// (Optional.) Set up debug tracing of the Xbox Live Service call API failures to the game UI.
	Microsoft::Xbox::Services::Configuration::EnableDebugOutputEvents = true;
	Microsoft::Xbox::Services::Configuration::DebugOutput += ref new Windows::Foundation::EventHandler<Platform::String^>(
		[=]( Platform::Object^, Platform::String^ debugOutput )
	{
		// Display Xbox Live Services API debug trace to the screen for easy debugging.
		dprintf( "[XSAPI Trace]: %s\n", ws2s(debugOutput->Data()));
	});
#endif

}

//////////////////////////////////////////////////////////////////////////

XboxPlatform::XboxPlatform()
{
	activated = true;
    marshaller   = 0;
    game         = 0;
    current      = 0;
    intro        = 0;
    view         = 0;
    gameShutdownGuard = 0;
	xboxLiveContext = nullptr;
	returnToEngagementFlag = 0;
	consumeAllFlag = 0;

	currentController = nullptr;
	currentUser = nullptr;

	trySignInOnActivation = false;
	liveBypassEstablished = false;

    Windows::UI::Core::CoreWindow^ window = Windows::UI::Core::CoreWindow::GetForCurrentThread();
    if(!window) RBXASSERT(false);
	
	window->Activated  += ref new TypedEventHandler<Windows::UI::Core::CoreWindow^,WindowActivatedEventArgs^>([=]( Platform::Object^ , WindowActivatedEventArgs^ args )
	{
		onWindowActivatedChanged(args);
	} ); 

    OSContext context;
    context.width  = window->Bounds.Right - window->Bounds.Left;
    context.height = window->Bounds.Bottom - window->Bounds.Top;
    context.hWnd   = (HWND)this;
    dprintf( "SetWindow: %d x %d\n", context.width, context.height );

    marshaller = new Marshaller;

    ::SetBaseURL(kBaseUrl);

    ContentProvider::setAssetFolder("content");


    Game::globalInit(false);
    loadLocalFFlags();
    fetchFFlags(kBaseUrl); // try fetching the flags anyway, might work
    overrideFastFlags();

    if(1)
    {
        Platform::String^ localStoragePathW = Windows::Storage::ApplicationData::Current->LocalFolder->Path;
        std::string localStoragePath = ws2s(localStoragePathW->Begin()) + "\\settings.xml";
        RBX::GlobalAdvancedSettings::singleton()->setSaveTarget( localStoragePath );
        RBX::GlobalAdvancedSettings::singleton()->loadState("");
		
		{
			RBX::Security::Impersonator impersonate(RBX::Security::RobloxGameScript_);
			std::string basicLocalStoragePath = ws2s(localStoragePathW->Begin()) + "\\basicsettings.xml";
			RBX::GlobalBasicSettings::singleton()->setSaveTarget( basicLocalStoragePath );
			RBX::GlobalBasicSettings::singleton()->loadState(basicLocalStoragePath);
		}

        CRenderSettingsItem::singleton().setFrameRateManagerMode(CRenderSettings::FrameRateManagerOff);
        CRenderSettingsItem::singleton().setQualityLevel(CRenderSettings::QualityLevel21);
    }

    startControllerBuffering();	

    //////////////////////////////////////////////////////////////////////////
    intro = new UnsecuredStudioGame(0, kBaseUrl, false, false);

    if(1)
    {
		DataModel::LegacyLock lock( intro->getDataModel().get(), DataModelJob::Write);
        controller  = boost::shared_ptr<XboxGameController>(new XboxGameController(intro->getDataModel(), controllerBuffer));
        
        if (auto uis = RBX::ServiceProvider::create<UserInputService>(intro->getDataModel().get()))
        {
            uis->setGamepadEnabled(true);
            uis->setKeyboardEnabled(true);
            uis->setMouseEnabled(true);
        }
        ServiceProvider::create<GamepadService>(intro->getDataModel().get());
        if (auto ps = ServiceProvider::create<PlatformService>(intro->getDataModel().get()))
        {
            ps->setPlatform(this, PlatformDatamodelType::AppShellDatamodel);
            // Seed the transition look that CameraManager:StartTransitionScreenEffect()
            // applies (GlobalSettings.Scene*). A pure black tint is never cleared here
            // because no ScreenManager fade runs until the shell has signed in, so the
            // frame would stay black forever on UWP.
            ps->brightness     = 0.3f;                                          // SceneBrightness
            ps->contrast       = 0.5f;                                          // SceneContrast
            ps->grayscaleLevel = 1.0f;                                          // SceneGrayscaleLevel
            ps->tintColor      = Color3(20.0f / 255.0f, 43.0f / 255.0f, 60.0f / 255.0f); // SceneTintColor
            ps->blurIntensity  = 3.0f;                                          // SceneMotionBlurIntensity
        }

		keyboard.reset(new KeyboardProvider());
        keyboard->registerTextBoxListener(intro->getDataModel().get());
    }


	ViewBase::InitPluginModules();	
	view = ViewBase::CreateView(CRenderSettings::Direct3D11, &context, &CRenderSettingsItem::singleton());
    view->initResources();

    switchView(intro);
    
    intro->getDataModel()->submitTask( 
        [=](...) -> void
        {
            shared_ptr<DataModel> dm = intro->getDataModel();

            Security::Impersonator impersonate(Security::RobloxGameScript_);

            dm->startCoreScripts(true, "XStarterScript");

            if( kIntroPlace && FFlag::Durango3DBackground)
                dm->loadContent( ContentId(kIntroPlace));

            auto player = Instance::fastSharedDynamicCast<Network::Player>(dm->create<Network::Players>()->createLocalPlayer(1));
            player->loadCharacter(true, "");
            dm->create<RunService>()->run();
            dm->gameLoaded();

            dprintf("DATAMODEL INTRO: 0x%p\n", dm.get());
        },
        DataModelJob::Write
    );

    userTranslator.reset(new UserIDTranslator(kApiUrl + kUserIdTranslatorEndpoint));
    xboxEvents_init();

	//////////////////////////////////////////////////////////////////////////
	// Initialize the Xbox Event Handling 
	initializeAuthEventHandlers();
	initializeNetworkConnectionEventHandlers();
}

XboxPlatform::~XboxPlatform() 
{
    xboxEvents_shutdown();
    switchView(0);

	shutdownDataModels();
}

void XboxPlatform::onWindowActivatedChanged(Windows::UI::Core::WindowActivatedEventArgs^ args)
{
	if (args->WindowActivationState == Windows::UI::Core::CoreWindowActivationState::CodeActivated || 
		args->WindowActivationState == Windows::UI::Core::CoreWindowActivationState::PointerActivated)
	{
		onActivated();
	}
	else
	{
		onDeactivated();
	}
}

void XboxPlatform::onProtocolActivated( Windows::ApplicationModel::Activation::IProtocolActivatedEventArgs^ args )
{
	// assumes that the play who recieved the game join notification(xbox) starts the game
	bool temporaryGamepadUser = false;
	dprintf("OnProtocolActivated(): args->Kind = %d\n", args->Kind);
	try
	{
	    auto uri = ref new Uri(args->Uri->RawUri);
	    auto raw = uri->RawUri;
	    auto host = uri->Host;

		Platform::String^ myUserXuid;
		Platform::String^ targetUserXuid;
		
		// use the current active user  as the currentgamepaduser
		if(!currentUser)
		{
			// UWP has no app-wide CoreApplicationContext::CurrentUser - XboxLiveUser ^ is the
			// only identity, so with nobody signed in there is nothing to fall back to.
			// failed join? signal for error message
			return;
		}
		
		XboxLiveContext^ tempUser = ref new XboxLiveContext(currentUser);
		MultiplayerSession^ session = nullptr;
	
		// Retrieve the target session using the activity handle
		Platform::String^ handle = uri->QueryParsed->GetFirstValueByName("handle");
		async(tempUser->MultiplayerService->GetCurrentSessionByHandleAsync(handle)).complete(
			[&session](MultiplayerSession^ t)
		{
				session = t;
		}
		).except( [](Platform::Exception^ e) -> void
		{
			dprintf( "%s exception [0x%x]: %S\n", __FUNCTION__, (int)e->HResult, e->Message->Data() );
		}
		).join();

		if(!session)
		{
			fireGameJoinedEvent(GameStartResult::GameStart_NoPlayer);
			return;
		}

		dprintf("Game::OnProtocolActivated:\n\tCurrentUser_XUID = %ws\n\tHost = %ws \n\tURI = %ws\n", currentUser->XboxUserId->Data(), host->Data(), raw->Data());	
	
		if(isStringEqualCaseInsensitive(host, L"inviteHandleAccept"))		
		{		
			dprintf("inviteHandleAccept\n");		
			myUserXuid = uri->QueryParsed->GetFirstValueByName("invitedXuid");
			targetUserXuid = uri->QueryParsed->GetFirstValueByName("senderXuid");		
		}
		else if(isStringEqualCaseInsensitive(host, L"activityHandleJoin"))		
		{
            dprintf("activityHandleJoin\n");	
            myUserXuid = uri->QueryParsed->GetFirstValueByName("joinerXuid");
            targetUserXuid = uri->QueryParsed->GetFirstValueByName("joineeXuid");
		}

		for(int i = 0; i < session->Members->Size; i++)
		{
			MultiplayerSessionMember^ player = session->Members->GetAt(i);
            if(isStringEqual(player->XboxUserId,targetUserXuid))
			{				
                int rbxId;
                if (XboxMultiplayerManager::parseFromXboxCustomJson(player->MemberCustomConstantsJson, "rbxId", &rbxId))
                {
					int pmpCreator;
					XboxMultiplayerManager::parseFromXboxCustomJson(session->SessionConstants->CustomConstantsJson, "pmpCreator", &pmpCreator);
                    gameInviteHandle.followUserId = rbxId;
                    gameInviteHandle.targetUserXuid = ws2s(targetUserXuid->Data());
					gameInviteHandle.pmpCreator = pmpCreator;
                    break;
                }
			}
		}

		if(temporaryGamepadUser) {
			currentUser = nullptr;
		}

		if(gameInviteHandle.followUserId == -1)
		{
			// error signal here TODO
			return;
	    }
	
	    // if the player is already logged in, we want to 
	    // shutdown any existing games and follow the join/invite
	    // otherwise we wait until the user authenticates
	    if(!currentUser) return;

	    boost::thread(
            [=]() 
		    { 
			    requestGameShutdown(false); 
			    startGame3(	GameJoin_Follow, gameInviteHandle.followUserId ); 
			    gameInviteHandle.targetUserXuid = "";
			    gameInviteHandle.followUserId = -1;
				gameInviteHandle.pmpCreator = 0;
		    } 
	    ).detach();

	}catch(Platform::Exception^ e)
	{
		// error signal here TODO
		dprintf( "%s exception [0x%x]: %S\n", __FUNCTION__, (int)e->HResult, e->Message->Data() );	
		if(temporaryGamepadUser) {
			currentUser = nullptr;
		}
	}
}

void XboxPlatform::onActivated()
{
    dprintf("OnActivated\n");
	activated = true;

	if (trySignInOnActivation)
	{
		tryToSignInActiveUser(currentController);
	}
}

void XboxPlatform::onDeactivated()
{
	activated = false;
}

void XboxPlatform::startEventHandlers()
{
	initValidSessionPoller();
}

void XboxPlatform::stopEventHandlers()
{
	removeValidSessionPoller();
}

void XboxPlatform::shutdownDataModels()
{
	RBX::GlobalBasicSettings::singleton()->saveState();
	RBX::GlobalAdvancedSettings::singleton()->saveState();

	delete exitVerb;
	exitVerb = 0;

	if (game)
	{
		game->shutdown();
		delete game;
		game = 0;
	}

	if(intro)
	{
		intro->shutdown();
		delete intro;
		intro = 0;
	}
}

void XboxPlatform::suspendViewXbox()
{
	if( game )
	{
		if (PlatformService* ps = ServiceProvider::find<PlatformService>(game->getDataModel().get()))
		{
			ps->suspendSignal();
		}
	}

	if(multiplayerManager)
	{
		dprintf("Multiplayer stopEventHandlers\n");
		multiplayerManager->stopMultiplayerListeners();
		if(current == game)
		{
			dprintf("\t leaveGameSession\n");
			multiplayerManager->leaveGameSession();
		}
	}

	RBX::GlobalBasicSettings::singleton()->saveState();
	RBX::GlobalAdvancedSettings::singleton()->saveState();

	///////////////////////////////////////////////////////////////////////////
	view->suspendView();// this needs to be the last thing we do on suspend
}

void XboxPlatform::voiceChatSetMuteState(int userId, bool mute)
{
    if (multiplayerManager)
    {
        if (mute)
            multiplayerManager->muteVoiceChatPlayer(userId);
        else
            multiplayerManager->unmuteVoiceChatPlayer(userId);
    }
}
unsigned XboxPlatform::voiceChatGetState(int userId)
{
    if (multiplayerManager)
    {
        return multiplayerManager->voiceChatGetState(userId);
    }
    return VoiceChatState::voiceChatState_UnknownUser;
}

void XboxPlatform::resumeViewXbox()
{
	view->resumeView();// this needs to be the first thing we do on resume
	///////////////////////////////////////////////////////////////////////////
    
    dprintf("resumeViewXbox\n");
}

void XboxPlatform::onNormalResume()
{
    if(multiplayerManager)
    {
        dprintf("Multiplayer startEventHandlers\n");
        multiplayerManager->startMultiplayerListeners();
        if (current == game)
        {
            dprintf("\t createGameSession\n");
            multiplayerManager->createGameSession();
        }	
    }
}

void XboxPlatform::xbEventPlayerSessionStart()
{
	if( !xboxLiveContext || !currentUser ) return;
 	EventWritePlayerSessionStart(
		xboxLiveContext->User->XboxUserId->Data(), // UserId
		&playerSessionGuid,	//PlayerSessionId
		L"",			//MulitlayercorrelationId
		0 ,				//GameplayModeId
		0 );			//DifficultyLevelId
}
void XboxPlatform::xbEventPlayerSessionEnd()
{
	if( !xboxLiveContext || !currentUser ) return;
	EventWritePlayerSessionEnd(
		xboxLiveContext->User->XboxUserId->Data(), // UserId
		&playerSessionGuid,	//PlayerSessionId
		L"",			//MulitlayercorrelationId
		0 ,				//GameplayModeId
		0 ,				//DifficultyLevelId
		0 );			// ExitStatusId
}
void XboxPlatform::xbEventPlayerSessionPause()
{
	if( !xboxLiveContext || !currentUser ) return;
	EventWritePlayerSessionPause(
		xboxLiveContext->User->XboxUserId->Data(), // UserId
		&playerSessionGuid,	//PlayerSessionId
		L"" );			//MulitlayercorrelationId
}
void XboxPlatform::xbEventPlayerSessionResume()
{
	if( !xboxLiveContext || !currentUser ) return;
	EventWritePlayerSessionResume(
		xboxLiveContext->User->XboxUserId->Data(), // UserId
		&playerSessionGuid,	//PlayerSessionId
		L"",			//MulitlayercorrelationId
		0 ,				//GameplayModeId
		0 );			//DifficultyLevelId
}


// SystemUI::ShowAccountPickerAsync does not exist on UWP. XboxLiveUser::SignInAsync is the
// equivalent and it needs a CoreDispatcher; these call sites run off the UI thread, so the
// dispatcher is taken from MainView (CoreWindow::GetForCurrentThread() would be null here).
static Windows::UI::Core::CoreDispatcher^ getMainThreadDispatcher()
{
	try
	{
		auto view = Windows::ApplicationModel::Core::CoreApplication::MainView;
		auto window = view ? view->CoreWindow : nullptr;
		return window ? window->Dispatcher : nullptr;
	}
	catch(Platform::Exception^ e)
	{
		dprintf("getMainThreadDispatcher: exception [0x%x]\n", (int)e->HResult);
		return nullptr;
	}
}

static std::mutex gPendingMutex;
static std::vector<int> gPendingRequests;
static std::map<int, long long> gFriendPlace;
static const int kRequestsHeaderId = 2000000002;

static long long friendPlace(int id)
{
	std::lock_guard<std::mutex> lock(gPendingMutex);
	auto it = gFriendPlace.find(id);
	return it == gFriendPlace.end() ? 0 : it->second;
}

static bool isPendingRequest(int id)
{
	std::lock_guard<std::mutex> lock(gPendingMutex);
	return std::find(gPendingRequests.begin(), gPendingRequests.end(), id) != gPendingRequests.end();
}

static void runFriendAction(int id, const char* action)
{
	std::thread([id, action]()
	{
		const std::string url = std::string(kBaseUrl) + "v1/users/" + std::to_string(id) + "/" + action;
		try
		{
			Http h(url);
			std::stringstream in("{}");
			std::string out;
			h.post(in, Http::kContentTypeApplicationJson, false, out);
			StandardOut::singleton()->printf(MESSAGE_INFO, "[friendreq] %s -> %.200s", url.c_str(), out.c_str());
		}
		catch (std::exception& e)
		{
			StandardOut::singleton()->printf(MESSAGE_INFO, "[friendreq] %s failed: %s", url.c_str(), e.what());
		}
		catch (...)
		{
			StandardOut::singleton()->printf(MESSAGE_INFO, "[friendreq] %s failed", url.c_str());
		}
		if (strcmp(action, "unfriend") != 0)
		{
			std::lock_guard<std::mutex> lock(gPendingMutex);
			gPendingRequests.erase(std::remove(gPendingRequests.begin(), gPendingRequests.end(), id), gPendingRequests.end());
		}
	}).detach();
}

static void showFriendDialog(int id, std::function<void(int)> joinFriend)
{
	Windows::UI::Core::CoreDispatcher^ disp = getMainThreadDispatcher();
	if (!disp)
		return;
	const bool request = isPendingRequest(id);
	const bool inGame = !request && friendPlace(id) > 0;
	disp->RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, ref new Windows::UI::Core::DispatchedHandler([id, request, inGame, joinFriend]()
	{
		using namespace Windows::UI::Popups;
		MessageDialog^ dlg = ref new MessageDialog(ref new Platform::String(request ? L"Do you want to accept this friend request?" : L"What do you want to do?"), ref new Platform::String(request ? L"Friend request" : L"Friend options"));
		unsigned int count = 0;
		if (request)
		{
			dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Accept"), ref new UICommandInvokedHandler([id](IUICommand^) { runFriendAction(id, "accept-friend-request"); })));
			dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Decline"), ref new UICommandInvokedHandler([id](IUICommand^) { runFriendAction(id, "decline-friend-request"); })));
			count = 2;
		}
		else
		{
			if (inGame)
			{
				dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Join Game"), ref new UICommandInvokedHandler([id, joinFriend](IUICommand^) { if (joinFriend) joinFriend(id); })));
				++count;
			}
			dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Unfriend"), ref new UICommandInvokedHandler([id](IUICommand^) { runFriendAction(id, "unfriend"); })));
			++count;
		}
		dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Close")));
		dlg->DefaultCommandIndex = 0;
		dlg->CancelCommandIndex = count;
		dlg->ShowAsync();
	}));
}

static const int kSearchEntryId = 2000000001;

static std::wstring widenUtf8(const std::string& in)
{
	if (in.empty())
		return std::wstring();
	int n = MultiByteToWideChar(CP_UTF8, 0, in.c_str(), (int)in.size(), nullptr, 0);
	std::wstring out(n > 0 ? n : 0, L'\0');
	if (n > 0)
		MultiByteToWideChar(CP_UTF8, 0, in.c_str(), (int)in.size(), &out[0], n);
	return out;
}

static std::string narrowUtf8(const std::wstring& in)
{
	if (in.empty())
		return std::string();
	int n = WideCharToMultiByte(CP_UTF8, 0, in.c_str(), (int)in.size(), nullptr, 0, nullptr, nullptr);
	std::string out(n > 0 ? n : 0, '\0');
	if (n > 0)
		WideCharToMultiByte(CP_UTF8, 0, in.c_str(), (int)in.size(), &out[0], n, nullptr, nullptr);
	return out;
}

static std::string urlEncode(const std::string& in)
{
	static const char* hex = "0123456789ABCDEF";
	std::string out;
	for (size_t i = 0; i < in.size(); ++i)
	{
		unsigned char c = (unsigned char)in[i];
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
			out += (char)c;
		else
		{
			out += '%';
			out += hex[c >> 4];
			out += hex[c & 15];
		}
	}
	return out;
}

static void showSimpleDialog(const std::wstring& title, const std::wstring& text, const std::wstring& yesLabel, std::function<void()> onYes)
{
	Windows::UI::Core::CoreDispatcher^ disp = getMainThreadDispatcher();
	if (!disp)
		return;
	disp->RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, ref new Windows::UI::Core::DispatchedHandler([title, text, yesLabel, onYes]()
	{
		using namespace Windows::UI::Popups;
		MessageDialog^ dlg = ref new MessageDialog(ref new Platform::String(text.c_str()), ref new Platform::String(title.c_str()));
		if (onYes)
			dlg->Commands->Append(ref new UICommand(ref new Platform::String(yesLabel.c_str()), ref new UICommandInvokedHandler([onYes](IUICommand^) { onYes(); })));
		dlg->Commands->Append(ref new UICommand(ref new Platform::String(onYes ? L"Cancel" : L"OK")));
		dlg->DefaultCommandIndex = 0;
		dlg->CancelCommandIndex = onYes ? 1 : 0;
		dlg->ShowAsync();
	}));
}

static void collectUsers(const std::string& body, const std::string& wanted, std::vector<std::pair<int, std::string> >& out)
{
	boost::shared_ptr<const Reflection::ValueTable> root = rbx::make_shared<const Reflection::ValueTable>();
	WebParser::parseJSONTable(body, root);
	auto num = [](boost::shared_ptr<const Reflection::ValueTable> t, const char* k, double& v) -> bool
	{
		auto it = t->find(k);
		if (it == t->end()) return false;
		if (it->second.isType<int>()) { v = it->second.get<int>(); return true; }
		if (it->second.isType<double>()) { v = it->second.get<double>(); return true; }
		return false;
	};
	auto str = [](boost::shared_ptr<const Reflection::ValueTable> t, const char* k, std::string& v) -> bool
	{
		auto it = t->find(k);
		if (it == t->end() || !it->second.isType<std::string>()) return false;
		v = it->second.get<std::string>();
		return true;
	};
	auto lower = [](std::string v) { for (size_t i = 0; i < v.size(); ++i) v[i] = (char)tolower((unsigned char)v[i]); return v; };
	std::vector<boost::shared_ptr<const Reflection::ValueTable> > rows;
	const char* const listKeys[] = { "data", "Data", "Users", "users" };
	for (size_t k = 0; k < 4; ++k)
	{
		auto it = root->find(listKeys[k]);
		if (it == root->end() || !it->second.isType<boost::shared_ptr<const Reflection::ValueArray> >()) continue;
		boost::shared_ptr<const Reflection::ValueArray> arr = it->second.get<boost::shared_ptr<const Reflection::ValueArray> >();
		for (size_t i = 0; i < arr->size(); ++i)
			if ((*arr)[i].isType<boost::shared_ptr<const Reflection::ValueTable> >())
				rows.push_back((*arr)[i].get<boost::shared_ptr<const Reflection::ValueTable> >());
	}
	rows.push_back(root);
	for (size_t i = 0; i < rows.size(); ++i)
	{
		double id = 0;
		std::string nm;
		if (!(num(rows[i], "id", id) || num(rows[i], "Id", id) || num(rows[i], "userId", id) || num(rows[i], "UserId", id)) || id <= 0)
			continue;
		if (!(str(rows[i], "name", nm) || str(rows[i], "Username", nm) || str(rows[i], "username", nm) || str(rows[i], "UserName", nm)))
			continue;
		std::pair<int, std::string> entry((int)id, nm);
		if (lower(nm) == lower(wanted))
			out.insert(out.begin(), entry);
		else
			out.push_back(entry);
	}
}

static void showResultDialog(std::shared_ptr<std::vector<std::pair<int, std::string> > > results, size_t index)
{
	Windows::UI::Core::CoreDispatcher^ disp = getMainThreadDispatcher();
	if (!disp || index >= results->size())
		return;
	disp->RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, ref new Windows::UI::Core::DispatchedHandler([results, index]()
	{
		using namespace Windows::UI::Popups;
		const int id = (*results)[index].first;
		const std::wstring who = widenUtf8((*results)[index].second);
		const bool more = index + 1 < results->size();
		std::wstring text = who;
		(void)more;
		MessageDialog^ dlg = ref new MessageDialog(ref new Platform::String(text.c_str()), ref new Platform::String(L"Search for friends"));
		dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Add friend"), ref new UICommandInvokedHandler([id](IUICommand^) { runFriendAction(id, "request-friendship"); })));
		dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Block"), ref new UICommandInvokedHandler([id](IUICommand^) { runFriendAction(id, "block"); })));
		dlg->Commands->Append(ref new UICommand(ref new Platform::String(L"Close")));
		dlg->DefaultCommandIndex = 0;
		dlg->CancelCommandIndex = 2;
		dlg->ShowAsync();
	}));
}

static void searchPlayer(const std::string& name)
{
	std::thread([name]()
	{
		const std::string base = kBaseUrl;
		const std::string enc = urlEncode(name);
		std::shared_ptr<std::vector<std::pair<int, std::string> > > results(new std::vector<std::pair<int, std::string> >());
		for (int attempt = 0; attempt < 3 && results->empty(); ++attempt)
		{
			std::string url = attempt == 0 ? base + "v1/users/search?limit=10&keyword=" + enc
				: attempt == 1 ? base + "users/get-by-username?username=" + enc
				: base + "v1/usernames/users";
			try
			{
				Http h(url);
				std::string body;
				if (attempt == 2)
				{
					std::stringstream in("{\"usernames\":[\"" + name + "\"],\"excludeBannedUsers\":true}");
					h.post(in, Http::kContentTypeApplicationJson, false, body);
				}
				else
					h.get(body);
				StandardOut::singleton()->printf(MESSAGE_INFO, "[search] %s -> %.300s", url.c_str(), body.c_str());
				collectUsers(body, name, *results);
			}
			catch (std::exception& e)
			{
				StandardOut::singleton()->printf(MESSAGE_INFO, "[search] %s failed: %s", url.c_str(), e.what());
			}
			catch (...)
			{
				StandardOut::singleton()->printf(MESSAGE_INFO, "[search] %s failed", url.c_str());
			}
		}
		if (!results->empty())
			showResultDialog(results, 0);
		else
			showSimpleDialog(L"Search for friends", L"No player found called " + widenUtf8(name) + L".", L"", std::function<void()>());
	}).detach();
}

static bool runningOnXbox()
{
	static bool xbox = []() -> bool
	{
		try
		{
			Platform::String^ family = Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily;
			return family && wcscmp(family->Data(), L"Windows.Xbox") == 0;
		}
		catch (Platform::Exception^)
		{
			return false;
		}
	}();
	return xbox;
}

static void beginPlayerSearch(KeyboardProvider* kp)
{
	if (!runningOnXbox())
	{
		Windows::UI::Core::CoreDispatcher^ disp = getMainThreadDispatcher();
		if (!disp)
			return;
		disp->RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, ref new Windows::UI::Core::DispatchedHandler([]()
		{
			using namespace Windows::Security::Credentials::UI;
			try
			{
				CredentialPickerOptions^ opt = ref new CredentialPickerOptions();
				opt->Caption = ref new Platform::String(L"Search for friends");
				opt->Message = ref new Platform::String(L"Type a username in the first box. The password box is not used.");
				opt->TargetName = ref new Platform::String(L".");
				opt->AuthenticationProtocol = AuthenticationProtocol::Basic;
				opt->AlwaysDisplayDialog = true;
				opt->CredentialSaveOption = CredentialSaveOption::Hidden;
				concurrency::create_task(CredentialPicker::PickAsync(opt)).then([](concurrency::task<CredentialPickerResults^> t)
				{
					try
					{
						CredentialPickerResults^ r = t.get();
						if (r && r->ErrorCode == 0 && r->CredentialUserName)
						{
							const std::string typed = narrowUtf8(std::wstring(r->CredentialUserName->Data()));
							size_t b = typed.find_first_not_of(" \t");
							size_t e = typed.find_last_not_of(" \t");
							StandardOut::singleton()->printf(MESSAGE_INFO, "[search] typed %s", typed.c_str());
							if (b != std::string::npos)
								searchPlayer(typed.substr(b, e - b + 1));
						}
					}
					catch (Platform::Exception^ ex)
					{
						StandardOut::singleton()->printf(MESSAGE_INFO, "[search] input dialog failed 0x%x", (int)ex->HResult);
					}
				});
			}
			catch (Platform::Exception^ ex)
			{
				StandardOut::singleton()->printf(MESSAGE_INFO, "[search] input dialog error 0x%x", (int)ex->HResult);
			}
		}));
		return;
	}
	if (!kp || KeyboardProvider::isActive())
	{
		StandardOut::singleton()->printf(MESSAGE_INFO, "[search] keyboard unavailable");
		return;
	}
	std::string title = "Search for friends";
	std::string description = "Enter a username";
	std::function<void(Platform::String^)> onOk = [](Platform::String^ text)
	{
		KeyboardProvider::release();
		const std::string typed = narrowUtf8(text ? std::wstring(text->Data()) : std::wstring());
		size_t b = typed.find_first_not_of(" \t");
		size_t e = typed.find_last_not_of(" \t");
		StandardOut::singleton()->printf(MESSAGE_INFO, "[search] typed %s", typed.c_str());
		if (b != std::string::npos)
			searchPlayer(typed.substr(b, e - b + 1));
	};
	std::function<void(void)> onCancel = []()
	{
		KeyboardProvider::release();
		StandardOut::singleton()->printf(MESSAGE_INFO, "[search] input cancelled");
	};
	kp->showKeyBoard(title, description, std::string(), (XboxKeyBoardType)0, onOk, onCancel);
}

static bool xboxLiveAvailable()
{
	static bool available = []() -> bool
	{
		if (LiveBypassed) return false; // Xbox Live is never used, sign in with the Better16 account only
		try
		{
			Platform::String^ family = Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily;
			if (family && wcscmp(family->Data(), L"Windows.Xbox") == 0)
				return true;
		}
		catch (Platform::Exception^)
		{
			return true;
		}

		try
		{
			auto dispatcher = getMainThreadDispatcher();
			if (!dispatcher)
				return false;

			auto user = ref new Microsoft::Xbox::Services::System::XboxLiveUser();
			concurrency::create_task(user->SignInSilentlyAsync(dispatcher)).get();
			return true;
		}
		catch (Platform::Exception^ e)
		{
			dprintf("xboxLiveAvailable: silent sign-in probe failed [0x%x]: %S - treating Xbox Live as unavailable\n",
				(int)e->HResult, e->Message ? e->Message->Data() : L"");
			return false;
		}
		catch (...)
		{
			return false;
		}
	}();
	return available;
}

static bool trySignInUser(Microsoft::Xbox::Services::System::XboxLiveUser^ user)
{
	if(!user) return false;
	if(!xboxLiveAvailable())
	{
		dprintf("trySignInUser: Xbox Live provider not available on this device, skipping sign-in\n");
		return false;
	}
	try
	{
		auto dispatcher = getMainThreadDispatcher();
		if(!dispatcher)
		{
			dprintf("trySignInUser: no main-thread dispatcher\n");
			return false;
		}
		auto result = concurrency::create_task(user->SignInAsync(dispatcher)).get();
		dprintf("trySignInUser: status=%d signedIn=%d\n",
			result ? (int)result->Status : -1,
			user->IsSignedIn ? 1 : 0);
		return user->IsSignedIn;
	}
	catch(Platform::Exception^ e)
	{
		dprintf("trySignInUser: exception [0x%x]: %S\n", (int)e->HResult, e->Message ? e->Message->Data() : L"");
		return false;
	}
	catch(...)
	{
		dprintf("trySignInUser: unknown exception\n");
		return false;
	}
}

static Microsoft::Xbox::Services::System::XboxLiveUser^ createDefaultXboxLiveUser()
{
	if(!xboxLiveAvailable())
	{
		dprintf("createDefaultXboxLiveUser: Xbox Live provider not available on this device\n");
		return nullptr;
	}
	try
	{
		auto systemUsers = concurrency::create_task(Windows::System::User::FindAllAsync()).get();
		if(!systemUsers || systemUsers->Size == 0)
		{
			return nullptr;
		}
		return ref new Microsoft::Xbox::Services::System::XboxLiveUser(systemUsers->GetAt(0));
	}
	catch(Platform::Exception^ e)
	{
		dprintf("createDefaultXboxLiveUser: exception [0x%x]: %S\n", (int)e->HResult, e->Message->Data() );
		return nullptr;
	}
}

static std::string g_xboxUserHash;
static std::wstring g_xboxUserHashXuid;
static RBX::mutex g_xboxUserHashMutex;

static std::string getXboxUserHash(Microsoft::Xbox::Services::System::XboxLiveUser^ user)
{
	if(!user) return std::string();

	{
		RBX::mutex::scoped_lock lock(g_xboxUserHashMutex);
		if(g_xboxUserHashXuid == user->XboxUserId->Data()) return g_xboxUserHash;
	}

	std::string hash;
	try
	{
		auto tokenResult = concurrency::create_task(
			user->GetTokenAndSignatureAsync(L"GET", L"https://xboxlive.com/", L"")).get();
		hash = ws2s(tokenResult->XboxUserHash->Data());
	}
	catch(Platform::Exception^ e)
	{
		dprintf("getXboxUserHash: exception [0x%x]: %S\n", (int)e->HResult, e->Message->Data() );
	}

	RBX::mutex::scoped_lock lock(g_xboxUserHashMutex);
	g_xboxUserHashXuid = user->XboxUserId->Data();
	g_xboxUserHash = hash;
	return hash;
}

// check the following to for a list of xbox privilege IDs
// https://developer.xboxlive.com/en-us/platform/development/documentation/software/Pages/KnownPrivileges_WXASx_T_jun15.aspx
bool XboxPlatform::checkXboxPrivileges(unsigned privilegeID) 
{
	if(LiveBypassed)
	{
		return true;
	}

	bool retval = false;
	if(currentUser) 
	{	
		try{
			// XSAPI's TitleCallableUI replaced Store::Product::CheckPrivilegeAsync. It is
			// synchronous and takes the same numbers - GamingPrivilege is the renumbered
			// KnownPrivileges set (XPRIVILEGE_MULTIPLAYER_SESSIONS = 254, etc).
			retval = Microsoft::Xbox::Services::System::TitleCallableUI::CheckGamingPrivilegeSilently(
				(Microsoft::Xbox::Services::System::GamingPrivilege)privilegeID);
		}
		catch(Platform::Exception^  e)
		{
			dprintf( "CheckPrivilege: %s exception [0x%x]: %S\n", __FUNCTION__, (int)e->HResult, e->Message->Data() );
		}
	}
	return retval;
}

void XboxPlatform::startControllerBuffering()
{
	controllerBuffer = shared_ptr<ControllerBuffer>(new ControllerBuffer);

	boost::thread( [=]()-> void 
	{
		RBX::Timer<RBX::Time::Fast> deltaTimer;

		while (controllerBuffer)
		{
			deltaTimer.reset();
			controllerBuffer->updateBuffer();

			float updateTime = deltaTimer.reset().msec();

			float sleepTime = controllerBuffer->getPollingMsec() - updateTime;
			if (sleepTime > 0.0f)
			{
				Sleep(sleepTime);
			}
			
		}
	} ).detach(); 
}

void XboxPlatform::endControllerBuffering()
{
	controllerBuffer.reset();
}


// GamepadButtons is a scoped enum on UWP, so widen everything to unsigned int before bit math.
#define ON_BUTTON_DOWN(curr, prev, flag) ((((unsigned int)(curr))^(unsigned int)(prev))&(unsigned int)(curr)&(unsigned int)(flag))
#define ON_BUTTON_UP(curr, prev, flag) ((((unsigned int)(curr))^(unsigned int)(prev))&(unsigned int)(prev)&(unsigned int)(flag))

namespace
{
	RBX::KeyCode translateVirtualKey(Windows::System::VirtualKey vk)
	{
		using Windows::System::VirtualKey;
		const int v = static_cast<int>(vk);
		if (v >= 65 && v <= 90)
			return static_cast<RBX::KeyCode>(v + 32);
		if (v >= 48 && v <= 57)
			return static_cast<RBX::KeyCode>(v);

		switch (v)
		{
		case 186:	return RBX::SDLK_SEMICOLON;
		case 187:	return RBX::SDLK_EQUALS;
		case 188:	return RBX::SDLK_COMMA;
		case 189:	return RBX::SDLK_MINUS;
		case 190:	return RBX::SDLK_PERIOD;
		case 191:	return RBX::SDLK_SLASH;
		case 192:	return RBX::SDLK_BACKQUOTE;
		case 222:	return RBX::SDLK_QUOTE;
		default:	break;
		}

		switch (vk)
		{
		case VirtualKey::Space:		return RBX::SDLK_SPACE;
		case VirtualKey::Enter:		return RBX::SDLK_RETURN;
		case VirtualKey::Escape:	return RBX::SDLK_ESCAPE;
		case VirtualKey::Tab:		return RBX::SDLK_TAB;
		case VirtualKey::Back:		return RBX::SDLK_BACKSPACE;
		case VirtualKey::Up:		return RBX::SDLK_UP;
		case VirtualKey::Down:		return RBX::SDLK_DOWN;
		case VirtualKey::Left:		return RBX::SDLK_LEFT;
		case VirtualKey::Right:		return RBX::SDLK_RIGHT;
		case VirtualKey::Shift:
		case VirtualKey::LeftShift:
		case VirtualKey::RightShift:	return RBX::SDLK_LSHIFT;
		case VirtualKey::Control:
		case VirtualKey::LeftControl:
		case VirtualKey::RightControl:	return RBX::SDLK_LCTRL;
		default:					return RBX::SDLK_UNKNOWN;
		}
	}

	RBX::KeyCode mapKeyToGamepad(RBX::KeyCode key, bool inMenu)
	{
		if (!inMenu)
			return key == RBX::SDLK_ESCAPE ? RBX::SDLK_GAMEPAD_BUTTONSTART : RBX::SDLK_UNKNOWN;

		switch (key)
		{
		case RBX::SDLK_RETURN:
		case RBX::SDLK_SPACE:		return RBX::SDLK_GAMEPAD_BUTTONA;
		case RBX::SDLK_ESCAPE:
		case RBX::SDLK_BACKSPACE:	return RBX::SDLK_GAMEPAD_BUTTONB;
		case RBX::SDLK_TAB:			return RBX::SDLK_GAMEPAD_BUTTONY;
		case RBX::SDLK_q:			return RBX::SDLK_GAMEPAD_BUTTONL1;
		case RBX::SDLK_e:			return RBX::SDLK_GAMEPAD_BUTTONR1;
		case RBX::SDLK_UP:
		case RBX::SDLK_w:			return RBX::SDLK_GAMEPAD_DPADUP;
		case RBX::SDLK_DOWN:
		case RBX::SDLK_s:			return RBX::SDLK_GAMEPAD_DPADDOWN;
		case RBX::SDLK_LEFT:
		case RBX::SDLK_a:			return RBX::SDLK_GAMEPAD_DPADLEFT;
		case RBX::SDLK_RIGHT:
		case RBX::SDLK_d:			return RBX::SDLK_GAMEPAD_DPADRIGHT;
		default:					return RBX::SDLK_UNKNOWN;
		}
	}

	bool isMousePointer(Windows::UI::Input::PointerPoint^ point)
	{
		return point != nullptr;
	}
}


void XboxPlatform::attachKeyboardMouse(Windows::UI::Core::CoreWindow^ wnd)
{
	using namespace Windows::UI::Core;
	using Windows::Foundation::TypedEventHandler;

	auto currentDataModel = [this]() -> shared_ptr<RBX::DataModel>
	{
		return current ? current->getDataModel() : shared_ptr<RBX::DataModel>();
	};

	auto enableDesktopInput = [](RBX::UserInputService* uis)
	{
		if (!uis->getKeyboardEnabled())
			uis->setKeyboardEnabled(true);
		uis->setMouseEnabled(true);
	};

	auto sendKey = [=](KeyEventArgs^ args, bool isDown)
	{
		if (KeyboardProvider::isActive())
			return;

		if (isDown && args->KeyStatus.WasKeyDown)
			return;

		RBX::KeyCode key = translateVirtualKey(args->VirtualKey);
		if (key == RBX::SDLK_UNKNOWN)
			return;

		if (static_cast<int>(key) == 55)
		{
			static std::atomic<bool> slashHeld(false);
			const bool shiftDown = (wnd->GetKeyState(Windows::System::VirtualKey::Shift) & CoreVirtualKeyStates::Down) == CoreVirtualKeyStates::Down;
			if (isDown ? shiftDown : slashHeld.load())
				key = RBX::SDLK_SLASH;
			slashHeld = isDown && key == RBX::SDLK_SLASH;
		}

		const RBX::KeyCode pad = mapKeyToGamepad(key, current == intro);
		if (pad != RBX::SDLK_UNKNOWN && controllerBuffer)
		{
			controllerBuffer->setVirtualButton(pad, isDown ? 1 : 0);
			args->Handled = true;
			return;
		}

		if (key == RBX::SDLK_LEFT || key == RBX::SDLK_RIGHT)
		{
			static std::atomic<bool> held[2];
			static std::atomic<bool> pumping(false);
			const int idx = key == RBX::SDLK_LEFT ? 0 : 1;
			held[idx] = isDown;
			args->Handled = true;
			if (isDown && !pumping.exchange(true))
			{
				std::thread([=]()
				{
					bool dragging = false;
					while (held[0] || held[1] || dragging)
					{
						const float dir = (held[1] ? 1.0f : 0.0f) - (held[0] ? 1.0f : 0.0f);
						const bool begin = dir != 0.0f && !dragging;
						const bool end = dir == 0.0f && dragging;
						shared_ptr<RBX::DataModel> m = currentDataModel();
						if (m && (dir != 0.0f || end))
						{
							dragging = dir != 0.0f;
							RBX::DataModel* raw = m.get();
							const std::pair<unsigned, unsigned> size = getRenderSize();
							const G3D::Vector3 mid(size.first * 0.5f, size.second * 0.5f, 0.0f);
							const G3D::Vector3 delta(dir * 5.0f, 0.0f, 0.0f);
							m->submitTask([=](...)
							{
								if (auto uis = RBX::ServiceProvider::find<UserInputService>(raw))
								{
									enableDesktopInput(uis);
									auto fire = [&](RBX::InputObject::UserInputType t, RBX::InputObject::UserInputState st, const G3D::Vector3& d)
									{
										shared_ptr<RBX::InputObject> in(new RBX::InputObject(t, st, mid, d, raw));
										uis->dangerousFireInputEvent(in, NULL);
									};
									if (begin)
										fire(RBX::InputObject::TYPE_MOUSEBUTTON2, RBX::InputObject::INPUT_STATE_BEGIN, G3D::Vector3::zero());
									if (dir != 0.0f)
										fire(RBX::InputObject::TYPE_MOUSEMOVEMENT, RBX::InputObject::INPUT_STATE_CHANGE, delta);
									if (end)
										fire(RBX::InputObject::TYPE_MOUSEBUTTON2, RBX::InputObject::INPUT_STATE_END, G3D::Vector3::zero());
								}
							}, DataModelJob::Write);
						}
						else if (dir == 0.0f)
							dragging = false;
						std::this_thread::sleep_for(std::chrono::milliseconds(16));
					}
					pumping = false;
				}).detach();
			}
			return;
		}

		shared_ptr<RBX::DataModel> dm = currentDataModel();
		if (!dm)
			return;

		const char ch = (key >= 32 && key < 127) ? static_cast<char>(key) : 0;
		RBX::DataModel* rawDm = dm.get();
		dm->submitTask([=](...)
		{
			if (auto uis = RBX::ServiceProvider::find<UserInputService>(rawDm))
			{
				enableDesktopInput(uis);
				uis->setKeyState(key, RBX::KMOD_NONE, ch, isDown);
			}
		}, DataModelJob::Write);
		args->Handled = true;
	};

	wnd->KeyDown += ref new TypedEventHandler<CoreWindow^, KeyEventArgs^>(
		[=](CoreWindow^, KeyEventArgs^ args) { sendKey(args, true); });
	wnd->KeyUp += ref new TypedEventHandler<CoreWindow^, KeyEventArgs^>(
		[=](CoreWindow^, KeyEventArgs^ args) { sendKey(args, false); });

	wnd->PointerCursor = ref new CoreCursor(CoreCursorType::Arrow, 0);

	auto fireMouse = [=](RBX::InputObject::UserInputType type, RBX::InputObject::UserInputState state,
		Windows::UI::Input::PointerPoint^ point, float wheel)
	{
		shared_ptr<RBX::DataModel> dm = currentDataModel();
		if (!dm)
			return;

		const Windows::Foundation::Rect bounds = wnd->Bounds;
		const std::pair<unsigned, unsigned> size = getRenderSize();
		const float sx = bounds.Width > 0 ? size.first / bounds.Width : 1.0f;
		const float sy = bounds.Height > 0 ? size.second / bounds.Height : 1.0f;

		static G3D::Vector3 lastPos;
		bool lockedCenter = false;
		if (auto lockUis = RBX::ServiceProvider::find<UserInputService>(dm.get()))
			lockedCenter = lockUis->getMouseType() == RBX::UserInputService::MOUSETYPE_LOCKCENTER;
		G3D::Vector3 pos(point->Position.X * sx, point->Position.Y * sy, wheel);
		if (lockedCenter && type != RBX::InputObject::TYPE_MOUSEMOVEMENT)
			pos = G3D::Vector3(size.first * 0.5f, size.second * 0.5f, wheel);
		const float sensitivity = RBX::GameBasicSettings::singleton().getMouseSensitivity();
		const G3D::Vector3 delta = type == RBX::InputObject::TYPE_MOUSEMOVEMENT ? (pos - lastPos) * sensitivity : G3D::Vector3::zero();
		lastPos = G3D::Vector3(pos.x, pos.y, 0);

		RBX::DataModel* rawDm = dm.get();
		dm->submitTask([=](...)
		{
			if (auto uis = RBX::ServiceProvider::find<UserInputService>(rawDm))
			{
				enableDesktopInput(uis);
				shared_ptr<RBX::InputObject> input(new RBX::InputObject(type, state, pos, delta, rawDm));
				uis->dangerousFireInputEvent(input, NULL);
			}
		}, DataModelJob::Write);
	};

	static bool buttonDown[3] = { false, false, false };
	static bool pointerSeen = false;

	auto updateButtons = [=](Windows::UI::Input::PointerPoint^ point)
	{
		auto props = point->Properties;
		const bool now[3] = { props->IsLeftButtonPressed, props->IsRightButtonPressed, props->IsMiddleButtonPressed };
		const RBX::InputObject::UserInputType types[3] = {
			RBX::InputObject::TYPE_MOUSEBUTTON1, RBX::InputObject::TYPE_MOUSEBUTTON2, RBX::InputObject::TYPE_MOUSEBUTTON3 };

		for (int i = 0; i < 3; ++i)
		{
			if (now[i] == buttonDown[i])
				continue;
			buttonDown[i] = now[i];
			fireMouse(types[i], now[i] ? RBX::InputObject::INPUT_STATE_BEGIN : RBX::InputObject::INPUT_STATE_END, point, 0.0f);
		}
	};

	wnd->PointerPressed += ref new TypedEventHandler<CoreWindow^, PointerEventArgs^>(
		[=](CoreWindow^, PointerEventArgs^ args)
	{
		if (isMousePointer(args->CurrentPoint))
			updateButtons(args->CurrentPoint);
	});
	wnd->PointerReleased += ref new TypedEventHandler<CoreWindow^, PointerEventArgs^>(
		[=](CoreWindow^, PointerEventArgs^ args)
	{
		if (isMousePointer(args->CurrentPoint))
			updateButtons(args->CurrentPoint);
	});
	static const bool onXbox = []() -> bool
	{
		try
		{
			return Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily == "Windows.Xbox";
		}
		catch (Platform::Exception^)
		{
			return false;
		}
	}();
	static bool cursorLocked = false;
	static bool rawMouseWorks = false;
	static Windows::Foundation::Point lockedLast;
	static bool haveLockedLast = false;

	auto mouseLockedByGame = [=]() -> bool
	{
		shared_ptr<RBX::DataModel> dm = currentDataModel();
		if (!dm)
			return false;
		auto uis = RBX::ServiceProvider::find<UserInputService>(dm.get());
		return uis && uis->getMouseType() == RBX::UserInputService::MOUSETYPE_LOCKCENTER;
	};

	auto syncCursorLock = [=]() -> bool
	{
		const bool lockNow = mouseLockedByGame();
		if (lockNow == cursorLocked)
			return lockNow;

		cursorLocked = lockNow;
		dprintf("[lockdbg] cursorLocked=%d\n", lockNow ? 1 : 0);
		try
		{
			if (lockNow && !onXbox)
				wnd->PointerCursor = nullptr;
			else
				wnd->PointerCursor = ref new CoreCursor(CoreCursorType::Arrow, 0);
		}
		catch (Platform::Exception^)
		{
		}

		if (lockNow)
		{
			shared_ptr<RBX::DataModel> dm = currentDataModel();
			if (dm)
			{
				const std::pair<unsigned, unsigned> size = getRenderSize();
				const G3D::Vector3 mid(size.first * 0.5f, size.second * 0.5f, 0.0f);
				RBX::DataModel* rawDm = dm.get();
				dm->submitTask([=](...)
				{
					if (auto uis = RBX::ServiceProvider::find<UserInputService>(rawDm))
					{
						enableDesktopInput(uis);
						shared_ptr<RBX::InputObject> input(new RBX::InputObject(
							RBX::InputObject::TYPE_MOUSEMOVEMENT, RBX::InputObject::INPUT_STATE_CHANGE, mid, G3D::Vector3::zero(), rawDm));
						uis->dangerousFireInputEvent(input, NULL);
					}
				}, DataModelJob::Write);
			}
		}
		return lockNow;
	};

	wnd->PointerMoved += ref new TypedEventHandler<CoreWindow^, PointerEventArgs^>(
		[=](CoreWindow^, PointerEventArgs^ args)
	{
		pointerSeen = true;
		if (!isMousePointer(args->CurrentPoint))
			return;

		const bool lockNow = syncCursorLock();

		if (lockNow)
		{
			const Windows::Foundation::Rect b = wnd->Bounds;
			const Windows::Foundation::Point center(b.X + b.Width / 2, b.Y + b.Height / 2);
			const Windows::Foundation::Point now = args->CurrentPoint->Position;
			if (!rawMouseWorks && haveLockedLast)
			{
				const bool atCenter = fabsf(now.X - (b.Width / 2)) < 2.0f && fabsf(now.Y - (b.Height / 2)) < 2.0f;
				if (!atCenter)
				{
					shared_ptr<RBX::DataModel> dm = currentDataModel();
					if (dm)
					{
						const float sensitivity = RBX::GameBasicSettings::singleton().getMouseSensitivity();
						const G3D::Vector3 delta((now.X - lockedLast.X) * sensitivity, (now.Y - lockedLast.Y) * sensitivity, 0.0f);
						const std::pair<unsigned, unsigned> lockSize = getRenderSize();
						const G3D::Vector3 lockPos(lockSize.first * 0.5f, lockSize.second * 0.5f, 0.0f);
						RBX::DataModel* rawDm = dm.get();
						dm->submitTask([=](...)
						{
							if (auto uis = RBX::ServiceProvider::find<UserInputService>(rawDm))
							{
								enableDesktopInput(uis);
								shared_ptr<RBX::InputObject> input(new RBX::InputObject(
									RBX::InputObject::TYPE_MOUSEMOVEMENT, RBX::InputObject::INPUT_STATE_CHANGE, lockPos, delta, rawDm));
								uis->dangerousFireInputEvent(input, NULL);
							}
						}, DataModelJob::Write);
					}
				}
			}
			lockedLast = now;
			haveLockedLast = true;
			try
			{
				wnd->PointerPosition = center;
			}
			catch (Platform::Exception^)
			{
			}
			return;
		}
		haveLockedLast = false;

		static bool rmbHeld = false;
		static Windows::Foundation::Point rmbAnchor;
		static Windows::Foundation::Point rmbLast;
		if (args->CurrentPoint->Properties->IsRightButtonPressed)
		{
			const Windows::Foundation::Point now = args->CurrentPoint->Position;
			if (!rmbHeld)
			{
				rmbHeld = true;
				rmbAnchor = now;
				rmbLast = now;
				return;
			}
			const float dx = now.X - rmbLast.X;
			const float dy = now.Y - rmbLast.Y;
			if (dx != 0.0f || dy != 0.0f)
			{
				shared_ptr<RBX::DataModel> dm = currentDataModel();
				if (dm)
				{
					const Windows::Foundation::Rect bounds = wnd->Bounds;
					const std::pair<unsigned, unsigned> size = getRenderSize();
					const float sx = bounds.Width > 0 ? size.first / bounds.Width : 1.0f;
					const float sy = bounds.Height > 0 ? size.second / bounds.Height : 1.0f;
					const float sensitivity = RBX::GameBasicSettings::singleton().getMouseSensitivity();
					const G3D::Vector3 pos(rmbAnchor.X * sx, rmbAnchor.Y * sy, 0.0f);
					const G3D::Vector3 delta(dx * sx * sensitivity, dy * sy * sensitivity, 0.0f);
					RBX::DataModel* rawDm = dm.get();
					dm->submitTask([=](...)
					{
						if (auto uis = RBX::ServiceProvider::find<UserInputService>(rawDm))
						{
							enableDesktopInput(uis);
							shared_ptr<RBX::InputObject> input(new RBX::InputObject(
								RBX::InputObject::TYPE_MOUSEMOVEMENT, RBX::InputObject::INPUT_STATE_CHANGE, pos, delta, rawDm));
							uis->dangerousFireInputEvent(input, NULL);
						}
					}, DataModelJob::Write);
				}
			}
			try
			{
				wnd->PointerPosition = Windows::Foundation::Point(wnd->Bounds.X + rmbAnchor.X, wnd->Bounds.Y + rmbAnchor.Y);
				rmbLast = rmbAnchor;
			}
			catch (Platform::Exception^)
			{
				rmbLast = now;
			}
			return;
		}
		rmbHeld = false;

		fireMouse(RBX::InputObject::TYPE_MOUSEMOVEMENT, RBX::InputObject::INPUT_STATE_CHANGE, args->CurrentPoint, 0.0f);
	});
	wnd->PointerWheelChanged += ref new TypedEventHandler<CoreWindow^, PointerEventArgs^>(
		[=](CoreWindow^, PointerEventArgs^ args)
	{
		if (!isMousePointer(args->CurrentPoint))
			return;
		const float wheel = args->CurrentPoint->Properties->MouseWheelDelta > 0 ? 1.0f : -1.0f;
		fireMouse(RBX::InputObject::TYPE_MOUSEWHEEL, RBX::InputObject::INPUT_STATE_CHANGE, args->CurrentPoint, wheel);
	});

	try
	{
	Windows::Devices::Input::MouseDevice::GetForCurrentView()->MouseMoved +=
		ref new TypedEventHandler<Windows::Devices::Input::MouseDevice^, Windows::Devices::Input::MouseEventArgs^>(
		[=](Windows::Devices::Input::MouseDevice^, Windows::Devices::Input::MouseEventArgs^ args)
	{
		syncCursorLock();
		if (pointerSeen && !cursorLocked)
			return;

		shared_ptr<RBX::DataModel> dm = currentDataModel();
		if (!dm)
			return;

		if (args->MouseDelta.X != 0 || args->MouseDelta.Y != 0)
			rawMouseWorks = true;

		const float sensitivity = RBX::GameBasicSettings::singleton().getMouseSensitivity();
		const G3D::Vector3 delta(args->MouseDelta.X * sensitivity, args->MouseDelta.Y * sensitivity, 0.0f);
		const std::pair<unsigned, unsigned> rawSize = getRenderSize();
		const G3D::Vector3 rawPos = cursorLocked ? G3D::Vector3(rawSize.first * 0.5f, rawSize.second * 0.5f, 0.0f) : G3D::Vector3::zero();

		RBX::DataModel* rawDm = dm.get();
		dm->submitTask([=](...)
		{
			if (auto uis = RBX::ServiceProvider::find<UserInputService>(rawDm))
			{
				enableDesktopInput(uis);
				shared_ptr<RBX::InputObject> input(new RBX::InputObject(
					RBX::InputObject::TYPE_MOUSEMOVEMENT, RBX::InputObject::INPUT_STATE_CHANGE, rawPos, delta, rawDm));
				uis->dangerousFireInputEvent(input, NULL);
			}
		}, DataModelJob::Write);
	});
	}
	catch (Platform::Exception^)
	{
	}
}

void XboxPlatform::tick()
{
    RBXPROFILER_SCOPE("xbox",__FUNCTION__);
    marshaller->waitEvents();
    marshaller->processEvents();

    if( isRetail() ) return;

    // cheat codes:
    IVectorView<Windows::Gaming::Input::Gamepad^>^ gamepads = Windows::Gaming::Input::Gamepad::Gamepads;
    Windows::Gaming::Input::Gamepad^ gamepad;
    if (gamepads->Size)
    {
        GamepadReading gr = gamepads->GetAt(0)->GetCurrentReading();
		static GamepadReading prev_gr = Windows::Gaming::Input::Gamepad::Gamepads->GetAt(0)->GetCurrentReading();
        if (gr.LeftTrigger >= 0.98 && gr.RightTrigger > 0.98)
        {

            // interactive screen resize
            if(gr.RightThumbstickX >= 0.5){
                GameSettings::singleton().overscanPX += 1/1920.0f;
            }
            if(gr.RightThumbstickX <= -0.5){
                GameSettings::singleton().overscanPX -= 1/1920.0f;
            }
            if(gr.RightThumbstickY >= 0.5){
                GameSettings::singleton().overscanPY += 1/1080.0f;
            }
            if(gr.RightThumbstickY <= -0.5){
                GameSettings::singleton().overscanPY -= 1/1080.0f;
            }

			if(int(static_cast<unsigned int>(gr.Buttons) & static_cast<unsigned int>(GamepadButtons::LeftShoulder)))
			{
				switchView(intro);
			}

			if(int(static_cast<unsigned int>(gr.Buttons) & static_cast<unsigned int>(GamepadButtons::RightShoulder)) && game)
			{
				switchView(game);
			}

            if(int(ON_BUTTON_UP(gr.Buttons,prev_gr.Buttons, GamepadButtons::A)))
            {
				
				// crossroads 1818
				// Cube Eat Cube 248409235
				// Heroes 255280267
				/*
                boost::thread( 
                    [=]()-> void 
                    { 
                        static long flag = 0;
                        if( RBX::InterlockedCompareExchange( &flag, 1, 0) == 0 )
                        {
                            startGame3( GameJoin_Normal, 248409235 );

                            RBX::InterlockedExchange( &flag, 0 );
                        }
                    } 
                ).detach(); 
				*/
				
				//bool result = performHasLinkedAccount();
				//dprintf("performHasLinkedAccount Result: %s\n",(result)?"true":"false");
			
            }

            if(int(ON_BUTTON_UP(gr.Buttons,prev_gr.Buttons, GamepadButtons::B)))
            {
				/*
                if(game)
                    requestGameShutdown();
                else
				{
                    ExitProcess(0);
				}
				*/
				
				//bool result = performHasRobloxCredentials();
				//dprintf("performHasRobloxCredentials Results: %s\n", (result)?"true":"false");
            }
			
            if(int(ON_BUTTON_UP(gr.Buttons,prev_gr.Buttons, GamepadButtons::X)))
            {
				//multiplayerManager->requestJoinParty();
				/*
				std::string robloxname = "robloxCred8";
				std::string robloxpass = "hackproof123";
				std::string result;
				performAccountLink(robloxname,robloxpass,&result);
				dprintf("performAccountLink Results: %s\n", result.c_str());
				*/
				//multiplayerManager->recentPlayersList();
            }

            if(int(ON_BUTTON_UP(gr.Buttons, prev_gr.Buttons,GamepadButtons::Y)))
            {
				/*
				std::string robloxname = "robloxCred8";
				std::string robloxpass = "hackproof123";
				std::string result;
				performSetRobloxCredentials(robloxname, robloxpass, &result);
				dprintf("performSetRobloxCredentials Results: %s\n", result.c_str());
				*/

				//multiplayerManager->getInGamePlayers();
				//popupAccountPickerUI(InputObject::UserInputType::TYPE_GAMEPAD1);

			}
			if(int(ON_BUTTON_UP(gr.Buttons, prev_gr.Buttons,GamepadButtons::LeftThumbstick)))
			{
				popupHelpUI();
			}
			if(int(ON_BUTTON_UP(gr.Buttons, prev_gr.Buttons,GamepadButtons::Menu)))
			{
                boost::thread( [this]() { requestGameShutdown(false); } ).detach();
			}
            if(int(ON_BUTTON_UP(gr.Buttons,prev_gr.Buttons, GamepadButtons::DPadUp)))
            {
                current->getDataModel()->getGuiBuilder().toggleGeneralStats();
            }
            if(int(ON_BUTTON_UP(gr.Buttons,prev_gr.Buttons, GamepadButtons::DPadDown)))
            {
                current->getDataModel()->getGuiBuilder().togglePhysicsStats();
            }
            if(int(ON_BUTTON_UP(gr.Buttons,prev_gr.Buttons, GamepadButtons::DPadLeft)))
            {
                current->getDataModel()->getGuiBuilder().toggleNetworkStats();
            }
            if(int(ON_BUTTON_UP(gr.Buttons,prev_gr.Buttons, GamepadButtons::DPadRight)))
            {
                current->getDataModel()->getGuiBuilder().toggleRenderStats();
            }
        }
        prev_gr = gr;
    }
}
#undef ON_BUTTON_UP
#undef ON_BUTTON_DOWN


void XboxPlatform::requestGameShutdown(bool teleport)
{
    dprintf("requestGameShutdown");
    RBX::mutex::scoped_lock lock(gameMutex);
    requestGameShutdown_nolock(teleport);
}

void b16VoiceStop();

void XboxPlatform::requestGameShutdown_nolock(bool teleport)
{
    if( !game ) return;

    b16VoiceStop();

    removeVoiceChatPoller();
    switchView( teleport? 0 : intro);

	delete exitVerb;  exitVerb = 0;
    game->shutdown();
    delete game;      game = 0;
	RBX::GlobalBasicSettings::singleton()->saveState();
    RBX::GlobalAdvancedSettings::singleton()->saveState();

    InterlockedExchange( &gameShutdownGuard, 0 ); // release the guard
	
	if(!teleport) // do not clear the gamesession, since we need the pmpCreatorId from it to presist correct xbox join behavior
	{
		boost::thread(  // when you lose internet connection, this thing takes some time to realize that.
			[this]() ->void 
			{
				if(multiplayerManager) 
				{
					multiplayerManager->leaveGameSession();
				}
			}
		).detach();
	}
}

std::pair<unsigned, unsigned> XboxPlatform::getRenderSize() const
{   
    GameSettings& gs = GameSettings::singleton();
    if( current == intro || gs.overscanPX < 0 || gs.overscanPY < 0 )
        return std::make_pair(1920u, 1080u); 

    unsigned w = 0.5f + 1920 * clamp( gs.overscanPX, 0.1f, 1.0f );
    unsigned h = 0.5f + 1080 * clamp( gs.overscanPY, 0.1f, 1.0f );
    return std::make_pair(w, h); 
}


//////////////////////////////////////////////////////////////////////////

// Wrapper function for firing game join event since startGame3 has multiple return statements
void XboxPlatform::fireGameJoinedEvent(GameStartResult result)
{
	intro->getDataModel()->submitTask(
		[result](DataModel* dm) -> void
		{
			ServiceProvider::find<PlatformService>(dm)->gameJoinedSignal((int)result);
		},
			DataModelJob::Write);
}

GameStartResult XboxPlatform::startGame3( RBX::GameJoinType gt, int id )
{
    if( GetCurrentThreadId() == marshaller->getThreadId() )
    {
        RBXASSERT( !"Do not call startGame3() on the marshaller thread, it won't work!" );
		fireGameJoinedEvent(GameStart_Weird);
        return GameStart_Weird;
    }

	// Prevent gameplay based on xbox privileges here
	if(	!checkXboxPrivileges((unsigned)Microsoft::Xbox::Services::System::GamingPrivilege::MultiplayerSessions) ||
		!checkXboxPrivileges((unsigned)Microsoft::Xbox::Services::System::GamingPrivilege::UserCreatedContent))
	{
		fireGameJoinedEvent(GameStart_NoAccess);
		return GameStart_NoAccess;
	}

	const std::string reportCategory = "PlaceLauncherDuration";
	Time startTime = Time::nowFast();
	std::string requestType;
	switch(gt)
	{
		case RBX::GameJoin_PMPCreator:
		case RBX::GameJoin_PartyLeader: // partyleader join is considered the same kind of join
		case RBX::GameJoin_Normal:        requestType = "RequestGame"; break;
		case RBX::GameJoin_Instance:      requestType = "RequestGameJob"; break;
		case RBX::GameJoin_Follow:        requestType = "RequestFollowUser";   break;
		case RBX::GameJoin_Party:         requestType = "RequestPlayWithParty"; break;		   
		default:                          requestType = ""; break;
	}

    if(1)
    {
        RBX::mutex::scoped_lock lock(gameMutex);
		// at this point we are sure we can attempt a game join

        if (game)
	    {
		    fireGameJoinedEvent(GameStart_Already);
		    return GameStart_Already; // game already started
	    }

        game = new SecurePlayerGame(0, kBaseUrl, true);

        // lets show something on the screen as soon as possible
        switchView(game);

        std::string auth, token, scripturl;
    
        GameStartResult result;
        if(     GameStart_OK != (result = prepareGameLaunch(auth, token, scripturl, gt, id))
            ||  GameStart_OK != (result = initGame(auth, token, scripturl)) )
        {
            dprintf("startGame3() failed - cleanup and abort...\n");
			Analytics::EphemeralCounter::reportStats(reportCategory + "_Failed_" + requestType, (Time::nowFast() - startTime).seconds());
            // game was unable to init; maybe send a message to lua?
            switchView(intro);
            game->shutdown();
            delete game;
            game = 0;
            dprintf("startGame3() failed - end.\n");
		    fireGameJoinedEvent(result);
            return result;
        }
    }

	RBX::GlobalBasicSettings::singleton()->saveState();
    RBX::GlobalAdvancedSettings::singleton()->saveState();

	fireGameJoinedEvent(GameStart_OK);

    if (multiplayerManager)
    {
		if(gt == RBX::GameJoin_PMPCreator)
		{
			multiplayerManager->createGameSession(multiplayerManager->getLocalRobloxUserId());
		}
		else
		{
			multiplayerManager->createGameSession();        	
		}
	}
	else
	{
		dprintf("error: how did multiplayermanager get reset during startgame3?\n");
	}
	

	Analytics::EphemeralCounter::reportStats(reportCategory + "_Success_" + requestType, (Time::nowFast() - startTime).seconds());

    dprintf("Game Started.\n");
    return GameStart_OK;
}

int    XboxPlatform::netConnectionCheck()
{
    return 0;
}

void   XboxPlatform::setScreenResolution(double px, double py)
{
    GameSettings::singleton().overscanPX = px;
    GameSettings::singleton().overscanPY = py;
}

static bool variantNumber(const Reflection::Variant& v, double& out)
{
	if (v.isType<int>()) { out = v.get<int>(); return true; }
	if (v.isType<double>()) { out = v.get<double>(); return true; }
	if (v.isType<float>()) { out = v.get<float>(); return true; }
	return false;
}

int    XboxPlatform::fetchFriends(InputObject::UserInputType gamepadId, std::string* result)
{
	if (!LiveBypassed)
		return ::getFriends(result, userTranslator.get(), xboxLiveContext);

	Network::Players* players = intro->getDataModel()->find<Network::Players>();
	Network::Player* localplayer = players ? players->getLocalPlayer() : NULL;
	if (!localplayer)
	{
		StandardOut::singleton()->printf(MESSAGE_INFO, "[friends] no local player");
		return -1;
	}
	const int selfId = localplayer->getUserID();

	std::stringstream out;
	out << "{ \"friends\": [\n";
	bool first = true;
	bool asRequest = false;
	bool asSearch = false;
	{
		std::lock_guard<std::mutex> lock(gPendingMutex);
		gPendingRequests.clear();
		gFriendPlace.clear();
	}
	std::vector<int> friendIds;
	auto addFriend = [&](double uid, const std::string& name, bool online, double placeId, const std::string& placeName)
	{
		if (!first) out << ",\n";
		first = false;
		b16SetFriendOffline((int)uid, !online);
		if (asSearch)
		{
		}
		else if (!asRequest)
		{
			friendIds.push_back((int)uid);
			std::lock_guard<std::mutex> lock(gPendingMutex);
			gFriendPlace[(int)uid] = online ? (long long)placeId : 0;
		}
		else
		{
			std::lock_guard<std::mutex> lock(gPendingMutex);
			gPendingRequests.push_back((int)uid);
		}
		out << "    { \"xuid\" : \"" << (int)uid << "\", \"gamertag\" : \"" << name
			<< "\", \"display\" : \"" << name << "\", \"robloxuid\" : " << (int)uid
			<< (online && placeId > 0 ? (std::string(", \"PlaceId\" : ") + std::to_string((long long)placeId) + ", \"LastLocation\" : \"" + (placeName.empty() ? std::string("In Game") : placeName) + "\"") : std::string())
			<< ", \"status\" : \"Online\", \"rich\": [ { \"timestamp\" : 0, \"device\" : \"XboxOne\", \"title\" : \"" << (asSearch ? std::string("Search for players") : asRequest ? std::string("Friend request") : !online ? std::string("Offline") : std::string("Better16")) << "\", \"playing\" : false, \"presence\" : \"" << (online ? "Online" : "Offline") << "\" } ] }";
	};
	auto fetchBody = [&](const std::string& url, std::string& body) -> bool
	{
		try
		{
			Http http(url);
			http.get(body);
		}
		catch (std::exception& e)
		{
			StandardOut::singleton()->printf(MESSAGE_INFO, "[friends] %s failed: %s", url.c_str(), e.what());
			return false;
		}
		catch (...)
		{
			StandardOut::singleton()->printf(MESSAGE_INFO, "[friends] %s failed", url.c_str());
			return false;
		}
		StandardOut::singleton()->printf(MESSAGE_INFO, "[friends] %s -> %d bytes: %.700s", url.c_str(), (int)body.size(), body.c_str());
		return true;
	};
	auto asList = [](boost::shared_ptr<const Reflection::ValueTable> root, const char* key) -> boost::shared_ptr<const Reflection::ValueArray>
	{
		auto it = root->find(key);
		if (it == root->end() || !it->second.isType<boost::shared_ptr<const Reflection::ValueArray> >())
			return boost::shared_ptr<const Reflection::ValueArray>();
		return it->second.get<boost::shared_ptr<const Reflection::ValueArray> >();
	};
	auto readEntry = [&](const boost::shared_ptr<const Reflection::ValueTable>& f, const char* idKey, const char* nameKey) -> bool
	{
		auto id = f->find(idKey);
		auto name = f->find(nameKey);
		double uid = 0;
		if (id == f->end() || name == f->end() || !variantNumber(id->second, uid) || !name->second.isType<std::string>())
			return false;
		auto banned = f->find("IsBanned");
		if (banned != f->end() && banned->second.isType<bool>() && banned->second.get<bool>())
			return false;
		bool online = false;
		auto presence = f->find("Presence");
		if (presence != f->end() && presence->second.isType<std::string>())
		{
			const std::string& pv = presence->second.get<std::string>();
			online = !pv.empty() && pv != "Offline";
		}
		auto flag = f->find("IsOnline");
		if (flag != f->end() && flag->second.isType<bool>())
			online = flag->second.get<bool>();
		double placeId = 0;
		std::string placeName;
		auto pid = f->find("PlaceId");
		if (pid != f->end()) variantNumber(pid->second, placeId);
		auto pname = f->find("PlaceName");
		if (pname != f->end() && pname->second.isType<std::string>())
			placeName = pname->second.get<std::string>();
		for (size_t q = 0; q < placeName.size(); ++q)
			if (placeName[q] == '"' || placeName[q] == '\\' || (unsigned char)placeName[q] < 32) placeName[q] = ' ';
		addFriend(uid, name->second.get<std::string>(), online, placeId, placeName);
		return true;
	};

	int count = 0;
	for (int page = 1; page <= 5; ++page)
	{
		std::string body;
		if (!fetchBody(format("%sv1/users/%d/friends?page=%d", kBaseUrl, selfId, page), body))
			break;
		boost::shared_ptr<const Reflection::ValueTable> root = rbx::make_shared<const Reflection::ValueTable>();
		WebParser::parseJSONTable(body, root);
		boost::shared_ptr<const Reflection::ValueArray> list = asList(root, "Data");
		if (!list || list->empty())
			break;
		for (size_t i = 0; i < list->size(); ++i)
			if ((*list)[i].isType<boost::shared_ptr<const Reflection::ValueTable> >())
				if (readEntry((*list)[i].get<boost::shared_ptr<const Reflection::ValueTable> >(), "Id", "Username"))
					++count;

		double total = 0, pageSize = (double)list->size();
		auto t = root->find("Total");
		if (t != root->end()) variantNumber(t->second, total);
		auto ps = root->find("PageSize");
		if (ps != root->end()) variantNumber(ps->second, pageSize);
		if (page * pageSize >= total)
			break;
	}

	if (count == 0)
	{
		std::string body;
		if (fetchBody(format("%sfriends/json?userId=%d&currentPage=0&pageSize=200&friendsType=1", kBaseUrl, selfId), body))
		{
			boost::shared_ptr<const Reflection::ValueTable> root = rbx::make_shared<const Reflection::ValueTable>();
			WebParser::parseJSONTable(body, root);
			boost::shared_ptr<const Reflection::ValueArray> list = asList(root, "Friends");
			if (list)
				for (size_t i = 0; i < list->size(); ++i)
					if ((*list)[i].isType<boost::shared_ptr<const Reflection::ValueTable> >())
					{
						boost::shared_ptr<const Reflection::ValueTable> f = (*list)[i].get<boost::shared_ptr<const Reflection::ValueTable> >();
						if (readEntry(f, "UserId", "Username") || readEntry(f, "Id", "Username") || readEntry(f, "UserId", "UserName") || readEntry(f, "UserId", "Name"))
							++count;
					}
		}
	}
	{
		const std::string reqUrls[] = {
			format("%sv1/my/friends/requests", kBaseUrl),
			format("%sv1/users/%d/friends/requests", kBaseUrl, selfId),
			format("%sfriends/json?userId=%d&currentPage=0&pageSize=200&friendsType=2", kBaseUrl, selfId)
		};
		const char* const listKeys[] = { "Data", "data", "Friends", "Requests" };
		const char* const idKeys[] = { "Id", "id", "UserId", "RequesterId", "SenderId" };
		const char* const nameKeys[] = { "Username", "UserName", "name", "displayName", "Name" };
		int requests = 0;
		for (size_t u = 0; u < 3 && requests == 0; ++u)
		{
			std::string body;
			if (!fetchBody(reqUrls[u], body))
				continue;
			boost::shared_ptr<const Reflection::ValueTable> root = rbx::make_shared<const Reflection::ValueTable>();
			WebParser::parseJSONTable(body, root);
			for (size_t k = 0; k < 4; ++k)
			{
				boost::shared_ptr<const Reflection::ValueArray> list = asList(root, listKeys[k]);
				if (!list)
					continue;
				for (size_t i = 0; i < list->size(); ++i)
				{
					if (!(*list)[i].isType<boost::shared_ptr<const Reflection::ValueTable> >())
						continue;
					boost::shared_ptr<const Reflection::ValueTable> f = (*list)[i].get<boost::shared_ptr<const Reflection::ValueTable> >();
					double uid = 0;
					std::string nm;
					for (size_t a = 0; a < 5 && uid == 0; ++a)
					{
						auto it = f->find(idKeys[a]);
						if (it != f->end()) variantNumber(it->second, uid);
					}
					for (size_t a = 0; a < 5 && nm.empty(); ++a)
					{
						auto it = f->find(nameKeys[a]);
						if (it != f->end() && it->second.isType<std::string>()) nm = it->second.get<std::string>();
					}
					if (uid == 0)
					{
						auto fr = f->find("friendRequest");
						if (fr != f->end() && fr->second.isType<boost::shared_ptr<const Reflection::ValueTable> >())
						{
							boost::shared_ptr<const Reflection::ValueTable> frt = fr->second.get<boost::shared_ptr<const Reflection::ValueTable> >();
							auto sid = frt->find("senderId");
							if (sid != frt->end()) variantNumber(sid->second, uid);
							if (nm.empty() && uid > 0) nm = "User " + std::to_string((long long)uid);
						}
					}
					if (uid > 0 && !nm.empty() && std::find(friendIds.begin(), friendIds.end(), (int)uid) == friendIds.end())
					{
						if (requests == 0)
						{
							if (!first) out << ",\n";
							first = false;
							b16SetFriendOffline(kRequestsHeaderId, true);
							out << "    { \"xuid\" : \"" << kRequestsHeaderId << "\", \"gamertag\" : \"FRIEND REQUESTS\", \"display\" : \"FRIEND REQUESTS\", \"robloxuid\" : " << kRequestsHeaderId
								<< ", \"status\" : \"Online\", \"rich\": [ { \"timestamp\" : 0, \"device\" : \"XboxOne\", \"title\" : \" \", \"playing\" : false, \"presence\" : \"Offline\" } ] }";
						}
						asRequest = true;
						addFriend(uid, nm, false, 0, std::string());
						asRequest = false;
						++requests;
					}
				}
			}
		}
		StandardOut::singleton()->printf(MESSAGE_INFO, "[friends] %d friend requests", requests);
	}
	StandardOut::singleton()->printf(MESSAGE_INFO, "[friends] %d friends for user %d", count, selfId);
	out << "\n]\n }\n";
	*result = out.str();
	return 0;
}


// this assigns the account selected to pair with the controller supplied
int XboxPlatform::popupAccountPickerUI(InputObject::UserInputType gamepadId)
{
	if (gamepadId == InputObject::UserInputType::TYPE_NONE)
	{
		dprintf("No gamepad passed in\n");
		return AccountAuth_MissingGamePad;
	}

	// get the controller that prompted the accountpicker
	uint64 controllerGuid = controller->getGamepadGuid(gamepadId);
	IVectorView<Windows::Gaming::Input::Gamepad^>^ gamepads = Windows::Gaming::Input::Gamepad::Gamepads;
	Windows::Gaming::Input::Gamepad^ userGamePad = nullptr;
	// UWP Gamepad has no Id, so the guid stored for a mapped pad is its Gamepads index
	for(unsigned int i = 0; i < gamepads->Size; i++)
	{
		if((uint64)i == controllerGuid)
		{
			userGamePad = gamepads->GetAt(i);
			break;
		}
	}
	
	if(userGamePad)
	{	
		RBX::mutex::scoped_lock lock(controllerPairingMutex);

		// accountpicker sets the controller's user to the account selected
		// SystemUI::ShowAccountPickerAsync is gone on UWP - XboxLiveUser::SignInAsync is the
		// equivalent, and the chosen account lands in currentUser.
		Platform::String^ previousXboxUserId = currentUser ? currentUser->XboxUserId : nullptr;
		if(!currentUser)
		{
			currentUser = createDefaultXboxLiveUser();
		}
		if(currentUser && !trySignInUser(currentUser))
		{
			dprintf("popupAccountPickerUI: SignInAsync failed\n");
			currentUser = nullptr;
		}

		if(!userGamePad || !currentUser)
		{
			return 0; // user was signed out
		}

		if(previousXboxUserId && !isStringEqual(previousXboxUserId, currentUser->XboxUserId))
		{
			// new user selected, nothing needs to be changed
			returnToEngagementScreen(ReturnToEngage_AccountReselect);					
		}
	}
	return 0;
}

void XboxPlatform::popupGameInviteUI()
{
	dprintf("popupGameInviteUI(): game invites are not available.\n");
}

int XboxPlatform::popupHelpUI()
{
	// Windows::Xbox::ApplicationModel::Help::Show() is XDK-only (it snapped the system Help
	// app). XSAPI's TitleCallableUI exposes no help/support entry point and UWP has no
	// equivalent, so report failure to PlatformService::PopupHelpUI's script binding.
	dprintf("popupHelpUI(): no Xbox help UI is available on UWP.\n");
	return -1;
}

int XboxPlatform::launchPlatformUri(const std::string baseUri)
{
	dprintf("Open a URI in App\n");
	if(!currentUser)
	{
		dprintf("Xbox User not initialized\n");
		return -1;
	}

	// NOTE: can make this yielding to catch errors
	Windows::Foundation::Uri^ uri = ref new Windows::Foundation::Uri(ref new Platform::String(s2ws(&baseUri).c_str()));
	async(Windows::System::Launcher::LaunchUriAsync(uri)).detach();


	return 0;
}

int XboxPlatform::popupPartyUI(InputObject::UserInputType gamepadId)
{
    // Windows::Xbox::UI::SystemUI::LaunchPartyAsync() and Windows::Xbox::System::User::Users are
    // XDK-only. UWP has no API that opens the system party app (XSAPI's TitleCallableUI exposes no
    // party entry point), so this is a forced stub: keep the pure-virtual override and report
    // failure to PlatformService::PopupPartyUI's script binding.
    (void)gamepadId;
    beginPlayerSearch(keyboard.get());
    return 0;
}

int XboxPlatform::popupProfileUI(RBX::InputObject::UserInputType gamepadId, std::string xuid)
{
	dprintf("Note: popupProfileUI() needs to use Xbox Controller to propertly identify the user");

	{
		const int friendId = atoi(xuid.c_str());
		if (friendId == kSearchEntryId)
		{
			beginPlayerSearch(keyboard.get());
			return 0;
		}
		if (friendId == kRequestsHeaderId)
			return 0;
		if (friendId > 0)
		{
			showFriendDialog(friendId, [this](int id)
			{
				boost::thread([this, id]()
				{
					requestGameShutdown(false);
					startGame3(GameJoin_Follow, id);
				});
			});
			return 0;
		}
	}

	// UWP has no system-wide user list; XboxLiveUser ^ is the only identity
	if (!currentUser || !currentUser->IsSignedIn)
	{
		dprintf("User not signed in, cannot open ProfileCard\n");
		return -1;
	}

	try 
	{
		std::wstring wxuid(xuid.begin(), xuid.end());
		Platform::String^ pxuid = ref new Platform::String(wxuid.c_str());

		// XSAPI's TitleCallableUI replaced SystemUI::ShowProfileCardAsync; it takes only
		// the target xuid and uses the signed-in user implicitly.
		async (Microsoft::Xbox::Services::System::TitleCallableUI::ShowProfileCardUIAsync(pxuid)).detach();
	}
	catch (Platform::Exception^ exc)
	{
		dprintf("Exception: [0x%x] %S\n", exc->HResult, exc->Message->Data());
		return -1;
	}

	return 0;
}

int XboxPlatform::getPMPCreatorId()
{
	if(multiplayerManager)
	{
		return multiplayerManager->getPMPCreatorId();
	}
	return -1;
}
int XboxPlatform::getTitleId()
{
    // XSAPI's TitleId is a UINT32 on the app-config singleton (the XDK exposed a string)
    return (int)Microsoft::Xbox::Services::XboxLiveAppConfiguration::SingletonInstance->TitleId;
}

shared_ptr<const RBX::Reflection::ValueTable> XboxPlatform::getVersionIdInfo()
{
	shared_ptr<RBX::Reflection::ValueTable> versionInfo = rbx::make_shared<Reflection::ValueTable>();

	Windows::ApplicationModel::Package^ currentPackage = Windows::ApplicationModel::Package::Current;
	if (currentPackage)
	{
		Windows::ApplicationModel::PackageVersion currentPackageVersion = currentPackage->Id->Version;
		(*versionInfo)["Major"] = (int)currentPackageVersion.Major;
		(*versionInfo)["Minor"] = (int)currentPackageVersion.Minor;
		(*versionInfo)["Build"] = (int)currentPackageVersion.Build;
		(*versionInfo)["Revision"] = (int)currentPackageVersion.Revision;	
	}

	return versionInfo;
}

void XboxPlatform::showKeyBoard(std::string& title, std::string& description, std::string& defaultText, unsigned keyboardType, DataModel* dm)
{
    keyboard->showKeyBoardLua(title, description, defaultText, (XboxKeyBoardType)keyboardType, dm);
}

shared_ptr<const Reflection::ValueTable> XboxPlatform::getPlatformUserInfo()
{
	shared_ptr<Reflection::ValueTable> userInfoTable = rbx::make_shared<Reflection::ValueTable>();
	if (currentUser)
	{
		Network::Player* localplayer = intro->getDataModel()->find<Network::Players>()->getLocalPlayer();
		(*userInfoTable)["Gamertag"] = ws2s(currentUser->Gamertag->Data());
		(*userInfoTable)["XboxUserId"] = ws2s(currentUser->XboxUserId->Data());
		(*userInfoTable)["RobloxUserName"] = localplayer->getName();
		(*userInfoTable)["RobloxUserId"] = localplayer->getUserID();
	}
	else if (LiveBypassed)
	{
		Network::Players* players = intro->getDataModel()->find<Network::Players>();
		Network::Player* localplayer = players ? players->getLocalPlayer() : NULL;
		if (localplayer)
		{
			(*userInfoTable)["Gamertag"] = localplayer->getName();
			(*userInfoTable)["RobloxUserName"] = localplayer->getName();
			(*userInfoTable)["RobloxUserId"] = localplayer->getUserID();
		}
	}

	return userInfoTable;
}

void XboxPlatform::doTeleport(const std::string& auth, const std::string& ticket, const std::string& join)
{
    intro->getDataModel()->submitTask( 
        [=](...)->void 
        {
			GameStartResult result = GameStart_Weird;
            if(1)
            {
                RBX::mutex::scoped_lock lock(gameMutex); // NOTE: relies on the fact that RBX::mutex is Win32 CriticalSection which is recursive

                dprintf("Teleport:\n\tauth: %s\n\tticket:%s\n\tjoinScript:%s\n\n", auth.c_str(), ticket.c_str(), join.c_str() );
                requestGameShutdown_nolock(true); // we hold the mutex

                RBXASSERT( !game );
                game = new SecurePlayerGame( 0, kBaseUrl, true );

				switchView(game);

                try
                {
                    std::string url = auth + "?suggest" + ticket;
                    std::string response;

                    dprintf("Teleport re-auth: %s\n", url.c_str() );

                    Http h(url);
                    h.additionalHeaders[Http::kRBXAuthenticationNegotiation] = b16SiteDomain;
                    h.get(response);

                    dprintf("Teleport re-auth response: %s\n", response.c_str());
                }
                catch( std::exception& e )
                {
                    dprintf("Teleport re-auth failed:\n %s\n", e.what());
                    goto fail;
                }

                result = initGame( auth, ticket, join );
                if( result != GameStart_OK ) 
                    goto fail;
            } // mutex

			
			if (multiplayerManager)
			{	
				unsigned int pmpCreatorId = multiplayerManager->getPMPCreatorId();
				if( pmpCreatorId > 0)
					multiplayerManager->createGameSession(pmpCreatorId); //For PMP       
				else
					multiplayerManager->createGameSession();        
            }else{
				result = GameStart_Weird;
				goto fail;
			}
            return;

        fail:
            switchView(intro); // teleport failed, kick to main menu
            game->shutdown();
            delete game;
            game = 0;
			fireGameJoinedEvent(result);
            return;
        },
        DataModelJob::None
    );
}

bool XboxPlatform::isTeleportEnabled() const
{
    return true;
}



//////////////////////////////////////////////////////////////////////////
static std::string makePlaceLauncherUrl_Normal( int placeid, const std::string& gamerTag )
{
    return format("%s/Game/PlaceLauncher.ashx?request=RequestGame&placeId=%d&gamerTag=%s", kBaseUrl, placeid, gamerTag.c_str());
}

static std::string makePlaceLauncherUrl_Instance( int instanceId, const std::string& gamerTag  )
{
    return format("%s/Game/PlaceLauncher.ashx?request=RequestGameJob&gameId=%d&gamerTag=%s", kBaseUrl, instanceId, gamerTag.c_str());
}

static std::string makePlaceLauncherUrl_Follow( int followPlayer, const std::string& gamerTag  )
{
    return format("%s/Game/PlaceLauncher.ashx?request=RequestFollowUser&userId=%d&gamerTag=%s", kBaseUrl, followPlayer, gamerTag.c_str());
}

static std::string makePlaceLauncherUrl_Party( const std::string& gamerTag )
{
    return format("%s/Game/PlaceLauncher.ashx?request=RequestPlayWithParty&gamerTag=%s", kBaseUrl, gamerTag.c_str());
}

static std::string makePlaceLauncherUrl_PartyLeader( int placeid, const std::string& gamerTag  )
{
    return format("%s/Game/PlaceLauncher.ashx?request=RequestGame&IsPartyLeader=True&placeId=%d&gamerTag=%s", kBaseUrl, placeid, gamerTag.c_str());
}
		
RBX::GameStartResult XboxPlatform::prepareGameLaunch( std::string& authenticationUrl, std::string& authenticationTicket, std::string& scriptUrl, GameJoinType joinType, int id )
{
    // note: assumes gameMutex is locked
    Game* game = this->game;
    if( !game ) 
        return GameStart_Weird;
	std::string validationUrl = kApiUrl + userInfoEndpoint();

	HttpFuture validationResult = HttpAsync::get(validationUrl);
    if( !fetchFFlags(kBaseUrl) )
        return GameStart_WebError;

    overrideFastFlags();

    std::string gamerTag;
    if( xboxLiveContext )
    {
        gamerTag = ws2s( xboxLiveContext->User->Gamertag->Data() );
    }
    else if( !LiveBypassed )
    {
        return GameStart_Weird; // game start requires xbox auth, should not call befire that
    }

    std::string launcherUrl;

    switch (joinType)
    {
	case RBX::GameJoin_PMPCreator:
    case RBX::GameJoin_Normal:        launcherUrl = makePlaceLauncherUrl_Normal(id, Http::urlEncode(gamerTag)); break;
    case RBX::GameJoin_Instance:      launcherUrl = makePlaceLauncherUrl_Instance(id, Http::urlEncode(gamerTag)); break;
    case RBX::GameJoin_Follow:        launcherUrl = makePlaceLauncherUrl_Follow(id, Http::urlEncode(gamerTag));   break;
    case RBX::GameJoin_Party:         launcherUrl = makePlaceLauncherUrl_Party(Http::urlEncode(gamerTag)); break;
    case RBX::GameJoin_PartyLeader:   launcherUrl = makePlaceLauncherUrl_PartyLeader(id, Http::urlEncode(gamerTag));  break;
    default:                          launcherUrl = ""; break;
    }

    if( launcherUrl.empty() ) 
        return GameStart_Weird; // should not happen

	try{
		validationResult.wait();
	}catch(http_status_error &e){
		dprintf("FAIL: validationResult in PrepareGamelaunch: %s\n", e.what());
		return GameStart_NoPlayer;
	}
	catch(std::exception &e){
		dprintf("validationResult in PrepareGamelaunch: %s\n", e.what());
	}

    enum { kNumRetries = 30, kWaitPeriod = 1000 };

    for( int j=0; ; ++j)
    {
        if( j>kNumRetries )
        {
            dprintf("could not join the game [%s]", launcherUrl.c_str());
            return GameStart_WebError;
        }

        auto r = requestPlaceInfo(launcherUrl, authenticationUrl, authenticationTicket, scriptUrl);
        if( r == PlaceLaunch_Joining ) 
            break; // ok
        if( r < PlaceLaunch_Joining || r == PlaceLaunch_Error )
        {
            SleepEx(kWaitPeriod, FALSE);
            dprintf("Retrying connection attempt (%d)...\n", j+1);
            continue;
        }

        // errors
        switch (r)
        {
        case PlaceLaunch_Error: 
            dprintf( "Request '%s' got status = %d, might want to look into it.\n", launcherUrl.c_str(), r ); // might mean 'no such game', or 'bad request', ask our web team
            return GameStart_WebError;
        case PlaceLaunch_SomethingReallyBad:  
            return GameStart_WebError;
        case PlaceLaunch_Disabled:
        case PlaceLaunch_Restricted:
        case PlaceLaunch_Unauthorized:
            return GameStart_NoAccess;
        case PlaceLaunch_UserLeft:
            return GameStart_NoPlayer;
        case PlaceLaunch_GameEnded:
            return GameStart_NoInstance;
        case PlaceLaunch_GameFull:
            return GameStart_Full;
        default:
            return GameStart_Weird;
        }
    }

    return GameStart_OK;
}

static std::string moveHost(std::string s)
{
    const std::string to = b16SiteDomain;
    static const char* const hosts[] = { "better16.wtf" };
    for (const char* h : hosts)
    {
        for (const char* prefix : { "www.", "" })
        {
            const std::string from = std::string(prefix) + h;
            if (from == to) continue;
            size_t p = 0;
            while ((p = s.find(from, p)) != std::string::npos)
            {
                s.replace(p, from.size(), to);
                p += to.size();
            }
        }
    }
    return s;
}

RBX::GameStartResult XboxPlatform::initGame( const std::string& authUrlIn, const std::string& ticket, const std::string joinScriptUrlIn )
{
    const std::string authUrl = moveHost(authUrlIn);
    const std::string joinScriptUrl = moveHost(joinScriptUrlIn);
    std::string joinScript;
    try
    {  
        dprintf("InitGame2():\n  Auth: %s\n  Ticket: %s\n  joinScript: %s\n", authUrl.c_str(), ticket.c_str(), joinScriptUrl.c_str());
        Http(joinScriptUrl).get(joinScript); 
    } 
    catch( const RBX::http_status_error& e ) 
    { 
        dprintf( "initGame2(): join game: HTTP %d\n", e.statusCode );
        return GameStart_WebError; 
    }
    catch( const std::exception& e )
    {
        dprintf( "initGame2(): join game: %s\n", e.what() );
        return GameStart_WebError; 
    }

    if( joinScript.empty() )
    {
        dprintf( "initGame2(): bad server response (expected joinscript)\n" );
        return GameStart_WebError;
    }

    joinScript = moveHost(joinScript);
    dprintf( "Join script:\n%s\n", joinScript.c_str());

    shared_ptr<DataModel> dm = game->getDataModel();
    DataModel::hash = "ios,ios";

    if (1)
    {
        DataModel::LegacyLock lock( game->getDataModel().get(), DataModelJob::Write);

        Security::Impersonator impersonate(Security::RobloxGameScript_);

		// make sure the gamepad navigation info is the same in the game datamodel as it is in the appshell
        if (auto uis = RBX::ServiceProvider::create<UserInputService>(intro->getDataModel().get()))
        {
			uis->setGamepadEnabled(true);

			if (auto gameUIS = RBX::ServiceProvider::create<UserInputService>(dm.get()))
			{
				gameUIS->setGamepadEnabled(true);
				gameUIS->setKeyboardEnabled(true);
				gameUIS->setMouseEnabled(true);

				for (int i = 0; i < RBX_MAX_GAMEPADS; ++i)
				{
					InputObject::UserInputType gamepadType = GamepadService::getGamepadEnumForInt(i);
					bool isNavigationGamepad = uis->isNavigationGamepad(gamepadType);

					gameUIS->setNavigationGamepad(gamepadType, isNavigationGamepad);
				}
			}
        }

        ServiceProvider::create<GamepadService>(dm.get());
        ServiceProvider::create<PlatformService>(dm.get())->setPlatform(this, PlatformDatamodelType::GameDatamodel);
        TeleportService::SetCallback(this);
        {
            std::string tpbaseurl = kBaseUrl;
            if( tpbaseurl.back() == '/' ) tpbaseurl.pop_back();
            TeleportService::SetBaseUrl(tpbaseurl.c_str());
        }
        keyboard->registerTextBoxListener(dm.get());

        int firstNewLineIndex = joinScript.find("\r\n");
        game->configurePlayer(Security::COM, joinScript.substr(firstNewLineIndex+2), 0);
        dm->gameLoaded();
        dm->create<RunService>()->run();
        dm->startCoreScripts(true);
    }
    dprintf("DATAMODEL GAME: 0x%p\n", dm.get());
    // Better16 camera diagnostics (temporary): logs camera/character state a few seconds after joining
    try
    {
        dprintf("camdbg: starting diagnostic script\n");
        DataModel::LegacyLock camLock( dm.get(), DataModelJob::Write);
        if (ScriptContext* camSc = RBX::ServiceProvider::create<ScriptContext>(dm.get()))
        {
            static const unsigned char kCamBlob[]={211,39,17,18,4,31,247,199,51,188,155,214,105,96,63,13,17,4,227,183,181,168,135,92,89,77,43,152,249,242,207,159,165,149,122,67,117,56,19,228,236,220,169,143,150,128,172,52,17,36,1,212,252,202,162,127,93,91,85,169,183,51,255,52,128,180,153,122,125,219,48,15,61,229,164,219,198,33,107,98,73,196,41,122,20,104,211,213,25,141,55,59,38,63,83,223,129,211,179,130,132,124,82,58,41,12,253,206,205,208,152,106,113,118,75,101,21,248,205,157,11,69,21,17,93,80,47,247,1,242,220,187,188,237,168,111,73,62,18,141,235,239,189,218,16,134,111,13,55,45,23,239,90,203,191,41,127,107,0,75,171,133,109,36,193,172,190,235,5,180,140,56,97,242,211,119,143,164,216,123,85,72,39,126,149,236,174,148,157,146,111,59,72,88,19,243,239,221,183,147,130,13,91,11,41,44,250,207,193,201,166,115,101,102,66,23,25,165,235,155,185,160,138,95,113,69,54,3,21,234,210,167,185,143,126,75,93,84,26,239,225,241,198,147,133,158,98,55,41,59,14,219,205,200,170,127,145,109,86,35,53,2,242,199,217,167,158,107,125,124,58,15,1,25,230,179,165,182,130,87,73,83,46,251,237,208,202,159,177,181,118,67,85,26,18,231,249,255,190,139,157,164,90,47,33,1,6,211,197,238,162,119,105,75,78,27,29,174,239,158,197,157,150,98,101,93,55,23,34,249,219,187,129,165,127,95,124,65,35,225,219,39,199,7,145,140,107,57,52,177,13,219,203,84,178,113,172,249,85,43,15,159,252,219,245,196,149,123,35,100,77,40,65,13,150,98,137,41,135,67,17,84,37,227,103,244,211,131,113,152,119,69,28,60,23,171,180,27,8,169,117,134,112,24,77,245,37,181,92,204,171,127,243,104,79,238,19,48,224,195,197,188,241,93,248,94,110,140,28,8,251,167,165,168,189,210,65,119,118,199,117,241,192,46,49,106,156,186,77,54,70,225,218,105,223,0,172,36,56,160,54,8,139,72,248,174,212,254,85,88,207,31,53,72,147,187,185,166,1,40,136,85,167,2,133,246,244,183,145,158,40,156,7,204,30,29,236,129,149,216,109,9,71,110,126,60,35,207,159,191,94,217,177,245,115,126,116,137,221,223,133,106,197,103,86,225,31,110,74,22,206,175,227,149,115,138,2,76,43,247,135,36,206,107,174,140,47,208,106,36,65,227,227,252,203,8,162,10,60,58,129,43,18,84,244,140,13,104,50,95,117,27,29,0,107,155,193,150,6,87,65,88,183,3,59,118,184,195,142,120,11,107,81,230,81,33,216,74,199,151,141,2,97,34,25,48,45,201,214,240,179,113,154,253,109,190,74,211,67,94,174,216,163,75,27,96,73,59,145,141,217,28,206,23,53,103,181,215,10,177,171,105,62,218,162,130,54,79,125,62,32,122,240,224,191,135,225,17,87,107,55,10,27,145,157,205,9,121,66,219,10,239,119,73,30,221,142,252,150,149,66,94,120,182,84,220,235,135,244,132,211,115,53,76,45,211,131,238,140,84,240,154,50,235,44,99,7,76,183,123,224,175,253,120,81,7,163,34,178,41,80,200,193,175,244,214,238,123,88,8,203,252,49,16,87,174,115,86,54,91,5,56,114,251,185,164,247,253,217,70,31,239,253,70,215,147,85,136,121,110,126,10,84,207,159,82,236,82,57,112,82,3,55,53,139,198,57,191,139,83,101,116,43,93,146,29,164,214,96,10,112,200,3,143,175,63,129,241,61,146,165,148,227,61,204,18,119,144,98,199,139,3,4,174,45,164,188,4,59,79,223,253,241,251,121,104,85,185,97,17,31,184,213,230,52,2,125,20,51,19,191,156,221,182,150,0,97,52,113,103,41,144,77,175,226,149,153,99,105,37,28,68,12,221,1,214,161,128,149,120,116,55,105,21,251,223,239,201,159,123,65,109,67,85,43,72,227,152,144,172,159,79,74,80,59,227,8,244,243,143,229,157,115,132,77,54,31,213,108,226,183,171,147,129,111,29,176,42,245,209,155,200,167,114,255,238,208,82,97,0,193,193,144,61,155,115,59,88,55,12,96,13,222,207,169,232,131,81,72,208,138,246,200,232,197,151,137,144,77,57,78,32,19,226,8,216,150,151,152,104,91,9,170,49,235,207,209,101,161,128,103,96,83,15,85,179,132,121,255,176,143,75,91,80,119,170,81,228,183,204,207,156,127,65,61,168,220,238,164,246,26,142,244,167,58,51,40,38,214,219,238,208,175,122,133,116,83,55,37,10,250,237,202,159,155,96,105,96,63,3,17,23,229,170,180,187,135,91,89,95,32,215,253,227,206,135,161,148,148,71,69,212,20,244,231,196,187,152,157,184,95,56,63,44,3,192,193,244,167,100,124,24,75,8,20,124,239,172,211,60,147,112,99,72,55,20,12,9,223,188,172,60,127,92,67,88,35,224,248,136,199,101,183,235,10,86,88,119,106,171,178,177,193,245,236,27,50,119,69,125,130,174,191,179,236,31,16,19,45,99,118,105,139,219,206,205,249,53,6,51,78,146,101,150,180,254,133,253,5,53,105,72,116,152,153,146,214,225,246,200,12,80,84,68,40,215,220,236,171,58,9,77,111,111,51,20,3,223,248,152,244,15,8,46,6,72,101,97,173,206,210,208,230,33,60,56,70,158,139,159,140,254,233,211,7,86,45,80,97,134,139,150,214,234,236,84,24,71,76,83,140,197,209,225,138,83,54,104,71,47,25,238,128,210,217,195,181,127,39,61,93,103,67,145,165,212,157,156,143,78,5,37,126,139,185,145,174,242,251,231,14,83,107,67,100,175,141,177,221,11,145,116,86,30,37,222,159,162,168,216,187,59,2,19,86,123,120,107,85,179,243,218,232,56,45,45,43,203,149,133,162,183,161,197,31,55,45,5,95,224,233,42,168,171,255,233,56,18,99,77,100,135,172,184,194,0,22,30,32,104,109,113,140,218,130,193,225,17,0,54,67,68,104,145,190,217,204,61,127,205,48,41,3,135,140,152,162,170,129,140,107,9,61,99,47,172,148,182,217,147,133,136,66,116,92,126,145,174,174,180,191,31,30,23,126,80,122,103,149,211,208,194,234,47,56,22,93,158,108,145,163,131,195,247,20,50,58,1,93,237,237,229,239,143,208,234,12,19,86,18,7,213,145,205,205,40,30,2,38,111,85,11,243,67,181,203,173,71,30,61,82,127};
            camSc->executeInNewThread(RBX::Security::RobloxGameScript_, ProtectedString::fromBytecode(std::string((const char*)kCamBlob, sizeof(kCamBlob))), "CamDbg");
            static const unsigned char kCamBlob2[]={225,133,159,181,199,35,129,40,1,30,37,171,212,194,201,102,67,102,109,48,231,10,17,30,139,175,181,236,9,80,89,0,215,247,253,164,119,158,163,77,27,46,70,233,191,242,237,149,99,150,136,49,7,58,55,221,171,154,210,124,79,114,122,16,243,54,25,204,146,186,209,97,62,94,117,6,218,2,25,187,158,166,188,50,38,74,114,46,244,200,245,191,71,210,144,64,7,2,52,228,163,254,232,136,27,158,186,40,243,21,41,192,174,195,205,100,73,111,113,8,228,11,21,172,159,183,185,112,34,83,93,20,197,255,1,184,104,155,165,92,11,71,73,224,214,227,237,148,219,138,177,60,28,43,53,204,183,215,217,144,74,115,125,52,237,31,33,216,128,187,197,124,35,103,105,0,254,3,13,68,66,180,177,88,43,121,103,40,212,242,249,164,89,62,197,192,111,136,158,161,37,95,231,136,117,22,191,175,155,5,43,46,93,200,212,124,97,239,125,9,220,22,19,204,189,60,44,42,40,88,100,0,239,252,14,181,66,39,165,64,27,48,218,213,84,232,244,148,85,13,152,33,72,52,54,244,241,180,144,16,81,253,144,56,195,153,52,216,221,202,221,104,31,239,123,8,177,68,88,158,147,172,176,68,115,84,76,41,182,252,228,132,23,37,216,103,143,34,47,40,34,228,160,1,123,5,200,175,31,173,32,248,203,198,193,88,53,249,98,8,135,129,54,204,189,78,228,50,118,86,59,181,199,131,69,9,155,33,188,124,83,70,79,212,181,99,213,172,231,146,153,116,145,183,63,220,27,139,203,205,71,253,228,205,231,175,83,49,187,204,186,159,95,225,8,243,243,2,149,73,151,182,213,149,43,211,47,251,207,56,71,56,94,182,165,188,150,250,246,242,200,101,152,135,126,13,238,43,18,175,65,193,182,91,81,157,74,105,54,247,57,26,33,240,23,63,199,80,137,119,173,1,211,133,136,143,158,164,16,99,50,201,198,185,214,123,97,229,106,97,135,219,18,185,70,212,113,208,198,204,239,13,172,116,185,54,5,156,99,73,216,57,69,201,253,241,251,157,174,173,138,186,9,19,46,219,99,76,17,160,163,11,123,33,8,209,58,193,226,127,222,250,55,19,114,19,120,145,136,50,57,164,25,222,201,204,131,235,171,100,53,151,250,26,81,194,201,56,247,231,111,88,57,236,200,168,178,45,12,225,54,64,134,189,202,137,199,18,144,142,161,184,246,58,200,12,74,97,40,65,122,23,101,239,30,204,210,213,247,206,199,5,189,96,173,143,12,2,192,125,104,172,39,171,196,70,138,193,32,24,241,103,124,186,172,182,216,84,91,20,52,206,250,112,144,51,142,187,236,54,61,180,75,77,216,220,181,121,253,8,255,177,32,242,185,220,140,16,81,151,151,213,124,20,54,138,149,43,153,86,41,78,127,68,205,188,200,143,173,11,187,6,5,86,85,186,217,240,200,192,125,146,187,108,17,185,30,130,181,75,229,156,122,245,128,67,237,157,48,176,167,165,95,9,122,227,149,97,249,129,2,200,157,174,185,36,49,203,91,122,213,99,213,38,105,11,211,212,13,40,114,120,161,194,181,22,69,25,196,170,25,56,116,112,189,202,209,248,11,110,117,152,165,48,76,72,227,6,244,81,91,120,10,176,193,93,82,32,21,62,142,0,46,199,109,56,221,202,159,84,113,130,213,234,21,147,77,54,169,214,251,100,77,112,190,200,225,149,96,38,133,194,201,224,203,24,25,60,20,8,34,76,145,13,60,162,53,205,38,254,201,201,208,246,78,130,161,136,148,149,236,148,62,222,251,139,72,141,144,36,23,42,194,210,101,50,137,250,206,54,95,59,243,80,45,223,149,241,241,115,194,107,253,102,220,191,88,167,130,230,174,79,46,202,82,11,209,235,245,156,110,146,153,68,45,132,212,122,253,91,233,135,67,124,142,35,231,32,38,245,149,198,199,93,7,73,119,202,125,144,210,25,163,56,28,60,97,86,216,7,204,234,65,168,27,150,165,78,30,70,86,14,193,240,205,51,100,170,97,7,8,45,196,243,175,208,214,189,100,68,129,67,95,154,253,136,28,175,199,57,63,98,113,84,227,6,17,250,0,187,173,214,172,91,125,119,72,233,200,216,242,148,133,0,146,24,18,182,74,154,214,191,95,134,135,74,118,194,44,129,86,240,203,57,74,110,237,28,196,18,29,175,147,162,191,78,51,170,96,8,219,254,37,30,150,120,73,103,31,35,99,217,102,83,200,177,107,142,41,63,20,5,8,224,172,216,139,128,87,106,160,45,251,14,7,99,159,226,83,233,66,102,45,221,216,14,50,171,139,174,21,88,41,158,89,32,215,211,248,164,103,188,164,72,11,25,64,236,175,202,236,144,66,175,141,238,7,106,49,216,175,229,208,124,92,94,243,32,3,19,29,198,144,147,195,109,51,122,82,18,109,168,42,160,8,231,44,88,62,82,167,251,59,251,107,91,162,14,24,84,62,46,61,246,154,194,225,142,122,79,133,46,234,166,45,218,161,147,201,126,83,56,244,20,243,66,99,49,123,208,161,96,195,87,165,239,214,175,5,190,79,197,34,93,3,20,13,106,127,94,31,151,167,15,143,115,100,96,10,253,231,109,228,249,151,73,124,212,226,16,12,168,12,53,222,88,173,126,63,42,72,6,13,152,77,168,180,90,126,76,22,59,73,248,162,117,227,158,207,116,164,58,69,202,23,225,228,124,82,7,173,102,70,32,4,143,194,52,103,48,127,108,38,223,247,242,20,114,163,178,155,4,114,90,97,16,67,202,5,93,127,33,200,169,119,66,107,144,136,177,64,234,172,138,189,89,35,50,201,233,48,191,200,237,149,60,177,154,235,54,61,144,14,232,213,38,231,245,157,202,67,151,232,249,225,175,181,62,42,73,126,86,210,150,242,164,118,158,165,101,25,63,85,194,186,226,249,191,102,134,157,4,2,42,33,233,174,206,197,78,74,114,109,19,89,23,24,208,149,188,154,105,203,115,101,12,207,74,13,188,148,151,175,81,51,8,208,240,236,186,97,214,38,63,153,70,54,13,57,238,175,150,225,130,108,49,131,35,223,66,45,202,155,74,74,101,83,56,241,12,129,254,21,166,206,170,189,68,114,78,166,197,232,24,21,168,139,185,199,45,117,120,73,210,150,254,233,164,56,146,243,83,236,52,55,217,187,168,92,156,109,1,248,48,235,74,160,192,148,242,201,114,61,55,224,6,247,84,13,160,203,207,139,69,155,71,254,151,199,225,124,172,241,148,109,87,63,86,200,188,124,88,100,158,5,63,139,119,218,188,174,153,64,110,168,28,137,47,117,24,241,176,110,41,146,227,73,65,249,184,255,8,196,248,236,174,127,145,173,80,33,85,79,228,243,239,241,136,94,139,149,44,57,55,57,224,193,212,249,128,111,116,130,122,251,28,12,77,157,203,203,128,94,102,109,20,187,2,5,186,222,47,183,92,39,80,92,4,201,117,250,172,67,154,161,68,61,189,74,206,152,104,120,242,50,3,129,56,41,42,55,215,207,79,215,124,91,134,123,47,137,22,18,212,174,191,193,125,1,36,101,19,228,120,9,133,144,165,195,87,60,71,43,248,136,237,245,156,110,252,154,96,23,28,31,224,247,218,231,135,67,168,131,44,239,34,233,243,179,1,30,116,73,73,105,134,86,226,132,172,143,65,187,224,39,76,117,4,193,205,25,34,224,65,232,58,156,101,227,241,108,229,240,147,50,138,213,57,11,42,9,142,172,209,98,128,67,127,63,39,247,46,38,200,139,190,65,117,182,119,217,132,213,113,37,192,131,165,243,88,41,79,213,255,219,207,128,162,115,19,158,100,150,56,215,239,91,214,249,142,86,150,148,177,5,40,67,64,231,194,150,63,75,97,252,28,229,13,39,73,147,133,162,91,190,90,79,23,155,119,5,159,96,227,32,80,10,86,73,57,194,239,28,156,171,142,149,58,28,179,61,235,128,251,124,73,32,255,129,40,181,28,97,213,22,235,43,50,67,102,193,22,248,27,83,184,138,168,140,89,46,193,89,21,145,232,249,166,242,156,81,75,29,13,196,238,179,204,91,69,243,137,141,52,3,76,59,193,169,155,204,117,188,113,250,39,251,50,29,204,181,157,195,99,44,38,229,6,66,17,140,188,208,164,173,91,38,122,75,185,211,144,245,237,25,31,61,218,113,87,207,163,183,218,123,129,64,74,251,44,204,47,41,211,122,195,207,0,67,93,137,39,232,197,23,189,213,179,171,32,167,86,77,71,210,250,17,236,126,158,181,9,26,66,92,182,212,224,253,211,98,138,136,112,2,40,51,29,171,221,58,132,82,98,52,37,242,30,80,201,155,44,195,110,163,98,153,51,231,20,140,182,143,182,179,93,39,96,85,242,252,178,122,167,103,212,102,133,152,144,69,226,191,244,96,128,87,166,143,63,15,24,174,193,150,237,209,102,16,46,125,8,251,80,65,36,158,29,64,100,199,83,134,151,129,252,7,169,123,176,40,68,16,85,204,226,255,217,122,131,103,160,70,79,179,161,20,225,147,206,225,65,83,138,130,32,179,18,59,192,161,67,213,35,18,122,7,156,8,171,155,133,243,142,179,172,58,80,92,32,75,254,205,204,226,29,142,57,120,46,109,196,203,101,218,19,20,148,160,4,143,163,31,184,21,198,243,73,31,114,125,54,125,54,27,48,142,190,203,100,5,205,74,28,231,4,6,164,209,35,183,109,28,72,50,251,158,250,199,128,57,42,74,84,178,50,41,205,59,157,110,57,155,67,141,16,168,77,46,205,170,37,204,99,70,137,112,20,36,15,21,222,137,179,254,107,3,88,118,40,205,254,1,148,115,188,180,76,31,78,84,201,108,231,228,8,96,139,124,51,27,100,48,220,191,153,220,128,67,58,120,36,231,87,36,200,139,240,192,108,47,45,108,16,243,86,8,180,151,251,180,88,43,223,93,220,203,161,252,160,99,194,152,68,7,111,68,232,171,136,224,140,95,58,137,16,7,126,40,212,178,147,103,127,74,157,116,3,181,190,30,192,147,76,181,100,42,95,144,68,217,243,27,177,235,148,26,154,35,80,10,168,200,4,244,73,238,25,190,88,133,151,193,131,177,201,156,156,81,224,170,76,141,157,206,211,24,94,226,20,144,225,107,113,239,149,58,220,207,0,211,161,166,243,114,100,14,238,84,170,125,62,138,44,121,95,19,228,52,68,194,244,244,167,74,239,11,131,26,188,243,30,78,217,194,217,82,68,253,188,60,232,151,74,156,106,120,197,125,131,111,41,109,80,128,251,29,80,107,239,73,123,134,65,237,80,142,121,236,170,135,9,70,4,180,227,54,15,4,189,157,147,154,107,192,214,194,11,213,124,33,167,105,153,179,217,13,57,237,101,161,112,27,126,217,14,236,133,108,33,15,137,34,154,119,103,116,240,231,98,128,158,88,3,28,181,155,238,14,93,199,45,193,36,192,214,107,48,197,50,165,93,175,146,187,194,7,127,10,138,239,217,98,81,135,170,170,85,53,82,110,245,92,243,250,230,100,203,233,149,82,237,89,235,136,158,251,204,77,130,45,215,60,37,89,5,226,221,140,12,170,93,118,45,7,45,26,218,147,2,170,137,8,89,78,178,51,92,142,130,149,185,169,0,205,121,78,120,233,249,241,139,133,156,149,205,31,178,214,223,179,214,223,213,212,125,131,125,122,157,35,130,30,192,205,62,90,25,245,215,243,56,19,237,139,170,185,13,84,85,109,6,194,199,225,164,247,27,171,82,84,207,127,234,176,69,238,162,99,140,150,20,7,12,61,248,139,206,165,108,102,61,176,214,104,168,55,205,161,186,209,66,35,94,221,24,236,77,182,213,42,234,24,128,93,2,64,242,199,8,245,156,127,152,221,119,33,226,50,28,180,196,233,166,94,108,132,69,253,53,114,139,173,214,141,177,65,42,240,28,224,29,39,185,79,178,189,114,107,84,84,16,150,110,55,35,69,85,165,12,6,61,205,97,230,230,233,108,99,134,183,63,13,215,63,44,175,83,223,182,83,247,119,100,118,28,47,134,155,61,206,90,2,98,45,51,243,153,106,24,135,181,180,206,42,79,81,193,207,247,92,164,115,208,157,4,150,62,74,175,249,222,106,62,182,88,93,174,196,183,215,150,167,211,206,104,9,110,91,3,251,80,25,198,128,181,221,102,56,24,97,5,253,218,197,246,126,145,40,82,119,95,73,181,221,234,243,145,78,138,149,21,13,114,59,104,184,148,130,132,211,127,220,19,76,17,203,165,36,157,201,126,48,98,126,20,86,11,13,228,238,162,180,237,46,166,81,4,199,179,253,160,111,213,163,67,12,102,71,102,171,162,202,128,232,159,25,2,140,112,137,212,171,144,209,99,67,138,117,32,109,21,124,181,175,73,106,81,192,97,228,13,215,23,11,68,157,188,44,80,40,19,81,250,216,161,118,151,119,201,155,75,8,84,188,109,170,132,225,138,76,39,129,60,222,71,168,218,135,170,78,123,103,52,126,246,198,39,16,225,192,91,221,109,46,78,45,4,251,251,0,37,125,145,142,77,30,79,209,242,198,93,253,131,143,149,147,12,11,44,108,140,174,210,66,129,81,15,126,100,245,78,160,202,111,183,229,104,37,50,104,224,254,4,139,178,201,41,59,83,105,74,95,244,251,240,246,131,110,150,145,104,112,185,84,217,244,222,229,156,111,1,25,22,111,34,55,238,242,73,222,88,41,12,56,180,215,191,27,3,18,178,182,43,228,221,215,152,18,8,170,92,251,170,130,80,21,131,77,181,193,234,243,155,229,139,155,246,15,23,61,189,52,211,203,218,79,122,166,200,196,87,36,108,147,228,74,119,79,68,109,22,246,112,185,184,137,190,181,13,33,117,91,7,212,58,253,36,246,152,177,112,155,42,215,164,115,226,216,146,233,138,65,52,198,40,52,200,147,53,30,248,148,243,113,49,158,59,25,149,159,172,172,108,49,114,101,252,217,50,11,58,163,248,233,206,247,160,83,118,237,186,187,163,98,176,26,121,158,118,41,228,247,101,152,143,107,106,133,220,250,131,155,69,203,212,224,118,18,235,125,3,134,30,61,190,218,176,168,64,98,113,90,244,214,121,76,23,59,25,51,108,105,64,217,223,157,18,252,200,222,166,145,201,11,42,45,233,250,183,149,214,140,112,114,38,162,153,124,47,187,190,5,233,47,66,10,220,46,151,244,182,9,140,217,120,43,177,92,193,199,126,230,35,26,147,220,70,124,41,10,42,235,71,137,191,40,83,49,3,116,7,172,181,165,195,210,208,64,126,42,25,239,0,121,233,144,165,208,192,54,74,71,176,218,254,24,190,143,171,169,90,2,106,110,8,87,222,112,158,127,179,22,59,31,10,60,189,148,191,216,217,112,255,204,42,232,27,78,207,128,249,81,123,66,103,100,7,247,107,20,184,158,204,138,79,63,49,92,0,195,146,248,164,103,255,164,72,11,88,64,236,191,153,237,179,103,238,72,63,230,42,51,213,135,249,203,226,55,243,125,43,132,149,26,134,149,171,235,195,60,46,162,169,207,13,231,229,10,44,164,84,30,74,115,123,204,120,252,108,98,146,131,9,63,205,246,172,158,182,19,112,254,253,130,40,213,64,72,202,209,198,235,43,95,8,60,164,129,38,21,188,65,178,57,100,57,82,71,74,232,83,38,136,123,90,26,41,162,200,73,198,68,254,215,157,53,144,177,56,139,171,57,216,181,244,34,230,104,86,125,224,255,82,250,254,155,248,106,116,45,143,58,240,195,6,141,178,136,174,171,166,157,178,191,220,207,54,156,236,13,217,157,18,192,34,171,64,122,245,197,140,223,5,152,52,25,240,95,190,145,234,209,188,229,64,73,148,239,116,230,216,81,210,194,91,23,90,158,13,211,234,1,182,209,140,129,26,170,80,73,238,87,145,41,83,251,245,81,165,228,54,62,160,178,214,217,237,92,123,155,66,144,21,122,197,45,43,15,210,102,99,102,84,230,10,21,211,177,174,170,48,21,82,120,24,190,192,254,163,73,154,190,13,37,62,87,243,213,220,233,186,124,232,179,52,22,42,197,204,176,183,235,124,13,121,121,33,240,126,31,209,248,238,195,90,75,94,101,194,223,34,13,193,134,166,184,38,80,72,84,174,202,206,241,239,106,146,140,52,146,52,40,140,49,216,224,18,89,110,240,41,255,56,95,24,166,102,193,82,71,104,100,88,220,16,99,168,148,162,249,96,57,123,23,23,199,187,5,164,124,243,126,72,238,68,75,224,151,226,227,142,11,138,153,28,99,164,144,208,37,81,210,140,62,227,73,59,243,234,109,128,159,174,228,93,63,106,67,43,98,12,35,241,135,162,131,23,45,83,110,148,201,225,219,32,246,142,175,54,23,48,114,173,58,210,210,195,95,136,178,105,132,7,105,166,32,223,247,242,77,115,78,96,239,30,37,143,18,184,253,61,55,86,37,107,211,216,72,208,119,186,131,196,164,103,9,114,190,132,122,243,99,198,198,111,140,39,28,141,20,183,164,134,84,26,129,210,252,14,27,247,26,220,138,75,194,116,47,81,225,43,86,253,139,190,243,19,168,113,18,108,211,12,250,180,53,223,167,107,87,123,196,254,249,173,110,181,51,201,141,36,77,115,57,240,255,182,213,93,89,39,65,32,10,22,156,220,206,227,201,78,116,7,101,26,130,97,128,152,208,34,173,101,39,92,8,192,203,29,234,29,119,207,250,201,57,110,94,228,161,187,140,130,118,34,232,165,213,116,175,89,185,232,83,124,97,39,225,82,111,84,110,138,237,55,231,227,44,104,48,139,242,248,84,164,101,54,165,215,13,1,114,113,215,161,168,148,117,22,145,162,31,98,112,93,185,130,150,128,71,230,125,228,17,195,113,230,71,246,83,139,188,67,46,103,170,5,48,55,164,226,193,89,90,240,192,186,162,113,220,237,4,147,111,87,23,26,35,185,58,6,202,218,93,93,180,80,169,85,60,113,182,195,30,215,200,71,34,113,239,18,27,149,235,40,97,2,37,232,214,13,155,127,1,185,211,182,169,144,35,168,46,182,169,231,227,193,49,101,25,212,100,60,57,163,164,205,186,231,85,31,149,40,255,29,33,187,38,201,201,158,77,67,105,109,143,8,1,194,142,174,165,39,42,82,73,124,214,246,228,217,5,156,180,54,7,50,85,147,186,226,249,16,102,134,148,181,43,50,33,90,174,206,197,255,74,114,105,164,246,22,13,65,146,186,209,238,62,94,117,139,218,2,24,56,162,165,142,93,65,196,87,9,205,188,118,145,124,176,153,70,8,100,61,101,185,128,96,13,72,36,135,160,224,125,131,194,82,200,223,82,118,239,125,12,169,132,132,54,58,182,161,89,8,80,199,35,141,123,19,150,64,158,167,85,145,66,73,154,209,246,175,72,115,138,242,57,139,231,63,118,118,210,219,157,203,110,125,100,124,1,57,132,107,170,5,237,37,60,48,175,154,29,111,180,133,139,19,64,43,255,216,220,211,164,120,190,27,207,157,70,50,29,64,42,52,251,197,236,222,160,255,83,3,38,9,98,173,205,176,92,17,110,119,53,89,81,24,114,147,146,231,229,19,37,12,8,217,211,197,128,127,32,129,36,35,70,97,86,72,207,54,143,107,13,130,204,6,189,28,220,21,214,221,196,247,194,62,114,30,28,74,197,134,73,76,121,90,102,3,7,254,56,30,72,130,52,185,155,145,92,204,29,202,244,248,164,127,25,220,111,2,58,193,221,166,158,176,3,235,45,154,197,11,167,175,227,178,69,72,57,86,112,254,101,234,22,155,139,142,182,101,39,34,209,202,85,198,18,187,233,179,166,92,72,53,158,60,162,139,29,134,205,97,39,244,89,158,128,74,253,36,12,140,210,148,178,22,215,241,159,168,201,177,13,70,109,83,179,28,66,229,16,250,150,129,119,44,80,51,165,31,0,103,101,24,61,160,243,255,84,176,115,40,125,13,85,244,154,182,57,136,52,219,147,44,214,100,111,192,5,145,177,100,52,41,221,56,89,127,111,220,239,56,98,97,22,46,221,20,51,72,113,168,209,243,171,76,244,25,23,224,47,152,121,132,86,228,213,88,254,101,179,191,56,91,18,24,132,7,90,114,213,107,203,202,110,120,108,3,21,239,22,24,196,26,182,183,114,55,233,103,136,211,226,50,246,83,70,167,115,28,71,237,236,131,236,230,180,43,136,132,55,120,55,42,97,177,211,193,226,221,223,61,229,88,30,20,236,168,218,182,112,179,110,68,85,255,143,59,243,147,174,171,23,55,143,123,218,98,246,253,188,203,154,161,88,179,189,83,115,81,48,232,197,176,1,71,246,7,24,38,220,185,200,212,112,191,124,113,161,241,18,15,198,146,178,221,235,60,82,67,8,213,18,57,53,143,178,151,121,146,249,115,121,205,228,201,230,101,150,38,64,29,99,46,199,179,219,8,138,88,193,133,60,245,30,51,212,236,198,140,118,66,108,58,231,228,62,150,186,201,48,190,32,60,184,28,99,100,250,9,243,104,154,47,64,2,71,18,240,137,228,237,144,237,155,133,40,23,190,37,220,74,215,221,59,95,107,90,230,224,8,40,135,154,151,193,110,2,97,104,178,227,20,134,236,129,142,181,74,62,70,85,91,207,242,204,163,115,27,159,70,133,40,67,248,187,223,9,129,15,130,141,14,1,35,42,207,166,5,192,9,87,149,134,144,4,20,22,82,146,231,225,6,86,36,13,138,218,74,53,243,103,166,163,80,43,2,233,205,118,152,240,168,157,104,148,81,7,98,35,101,191,210,195,140,87,91,135,39,191,30,20,198,24,211,222,113,66,121,108,20,247,10,229,185,10,172,177,66,172,194,65,65,219,226,249,182,119,144,190,3,180,43,90,236,116,240,235,137,96,32,140,180,134,40,61,254,169,197,194,100,209,115,125,106,224,25,30,215,150,170,195,169,41,95,158,12,205,142,65,176,151,180,123,68,5,203,83,122,203,166,245,31,102,211,21,83,13,60,184,229,176,152,225,172,95,243,194,44,252,218,37,210,245,213,238,115,42,57,113,24,118,14,69,152,138,213,77,89,51,91,66,5,164,235,5,230,120,158,166,77,49,64,9,240,195,224,166,214,109,202,15,255,178,68,110,221,171,189,200,159,83,74,100,34,229,27,219,204,159,160,199,104,3,123,109,105,245,27,69,221,132,140,191,90,59,76,84,101,195,237,119,30,127,150,223,180,168,62,58,189,187,140,249,140,93,143,249,233,3,36,33,212,163,236,211,121,146,108,1,27,226,70,27,197,155,158,137,103,183,88,106,31,155,252,0,174,46,134,169,80,166,80,205,240,205,230,215,152,236,159,217,153,4,178,184,226,191,232,94,143,79,93,217,43,187,28,40,232,207,254,218,48,115,198,166,170,218,6,17,136,139,111,54,91,35,124,220,12,195,198,253,164,103,30,177,72,235,46,203,241,245,228,230,128,83,1,156,32,61,34,37,192,239,71,195,96,1,241,40,249,155,4,196,125,205,195,165,242,230,22,101,174,219,12,3,228,159,224,175,1,45,83,105,248,203,134,245,157,43,146,154,212,10,198,62,101,181,202,201,13,87,110,185,175,248,50,25,210,166,214,241,229,109,169,116,73,251,62,17,174,149,153,178,209,63,72,77,52,92,225,21,146,127,138,188,232,31,66,89,240,105,226,253,181,10,134,143,40,55,46,53,224,175,210,221,129,114,251,93,48,243,142,99,43,99,51,243,181,98,80,99,205,226,27,0,52,132,189,176,216,40,70,155,248,237,119,245,156,112,22,3,131,106,238,69,240,152,198,139,155,27,135,238,88,216,30,46,212,20,210,222,119,79,96,106,148,224,22,29,196,103,161,162,117,2,90,96,14,141,239,100,168,85,143,8,177,138,7,77,132,205,243,233,12,43,122,129,40,15,114,32,159,239,239,130,130,87,162,155,104,244,250,201,122,139,194,137,129,121,36,220,189,242,10,245,172,139,56,181,88,134,71,70,1,181,245,254,156,119,158,46,198,17,12,69,236,227,248,228,176,99,134,27,44,3,75,50,198,170,113,196,126,114,114,97,176,59,20,30,55,143,178,128,104,63,239,116,29,216,102,1,189,65,178,165,44,51,95,192,0,222,254,103,153,111,130,10,69,19,41,169,201,163,219,81,142,74,87,129,38,247,6,183,11,16,129,198,119,70,164,114,40,237,27,38,242,150,242,182,98,147,108,116,0,214,179,3,218,117,182,184,76,31,74,57,127,195,66,229,128,103,138,153,16,214,54,208,68,190,212,198,143,131,118,124,61,98,149,61,204,121,162,198,200,43,244,123,16,225,3,33,180,133,173,224,46,46,46,85,220,69,99,195,77,174,150,29,70,18,58,97,104,175,136,91,28,94,6,229,216,120,187,65,38,171,18,213,108,86,121,167,31,252,19,241,214,140,159,81,120,50,79,247,57,206,233,146,231,103,167,68,92,34,83,67,4,203,236,232,165,255,184,10,188,22,149,229,137,56,205,223,209,210,110,175,77,126,18,5,172,21,83,123,105,37,122,109,224,226,250,21,61,147,150,208,167,238,41,33,135,194,238,161,172,99,134,247,205,5,113,57,230,239,72,139,251,200,2,49,54,134,91,235,217,254,138,123,222,200,245,120,47,195,7,29,161,148,186,198,104,63,198,167,25,223,211,4,159,135,60,179,77,39,72,196,224,234,251,69,132,111,179,157,76,11,54,61,215,176,218,249,136,26,113,97,244,123,58,41,241,165,215,213,116,5,28,242,231,186,29,14,156,143,186,234,103,51,222,91,192,82,246,1,160,125,145,165,68,81,11,7,140,56,246,242,151,228,143,147,120,10,47,49,71,41,210,201,28,86,118,105,185,215,3,83,202,147,138,199,105,53,127,11,9,192,12,101,106,136,171,2,94,35,121,74,243,128,242,209,138,115,150,210,68,23,92,99,243,202,145,229,191,88,130,143,33,19,54,179,209,167,204,136,120,91,241,112,28,251,178,175,206,1,181,71,26,93,230,21,155,163,193,200,169,111,3,186,80,50,117,76,244,229,25,78,67,110,174,88,240,14,50,121,20,140,210,127,165,87,101,34,226,234,30,79,136,223,198,109,112,67,51,99,11,167,109,8,184,155,11,144,92,47,188,122,32,215,81,229,164,135,158,25,86,158,213,20,84,17,221,234,235,119,40,202,213,125,142,14,220,3,210,213,124,21,118,90,36,89,124,25,197,40,166,176,84,66,62,101,8,207,17,159,167,179,175,185,73,189,93,81,242,202,143,98,165,109,199,205,146,29,55,60,136,191,219,105,128,171,126,143,15,226,32,56,248,190,196,222,89,26,235,119,22,221,144,18,252,135,166,189,74,9,79,173,1,221,227,9,140,115,138,169,114,156,95,12,215,207,248,253,172,101,143,133,2,27,32,181,218,134,137,156,134,78,75,248,60,250,154,128,122,170,220,100,170,108,217,221,24,170,72,206,182,210,210,177,121,10,30,45,252,139,83,171,162,38,194,157,98,152,31,21,232,75,218,245,164,79,186,10,55,23,28,45,246,200,143,215,75,63,43,115,41,150,70,25,48,149,232,127,52,2,216,217,219,191,151,134,171,123,188,42,87,39,84,204,220,166,187,225,155,171,142,183,103,28,179,31,128,160,194,104,131,27,67,133,8,116,59,178,209,251,198,215,64,59,100,56,60,231,44,188,200,163,174,23,221,5,52,8,169,181,244,168,49,67,178,161,58,61,97,71,185,191,206,157,48,99,231,188,76,26,40,2,165,11,206,208,32,79,3,119,4,224,18,23,192,137,182,193,72,39,25,90,23,228,28,144,142,183,166,140,97,165,126,81,218,88,193,193,156,47,9,218,68,5,45,46,224,40,210,225,230,89,145,153,106,251,8,168,236,52,213,105,109,70,63,14,229,239,14,2,248,13,157,78,88,112,72,70,34,73,248,50,162,123,154,42,78,30,87,75,224,104,227,237,132,203,143,145,40,166,43,53,204,1,215,217,144,252,115,125,36,50,25,1,204,42,187,197,124,141,103,105,39,80,6,13,183,131,238,56,78,43,122,164,233,255,115,255,176,213,129,109,70,35,56,70,231,166,220,238,149,66,130,137,60,61,165,36,199,128,42,207,124,23,78,133,20,235,6,50,241,147,182,169,54,178,84,122,51,94,230,49,151,127,162,177,12,37,87,82,9,198,24,244,221,107,142,137,90,136,33,26,175,52,247,155,203,87,122,161,88,243,8,2,93,144,163,201,84,57,239,117,63,158,5,80,49,147,171,205,159,52,234,65,61,192,119,231,230,68,13,128,167,36,3,65,115,75,205,154,167,224,121,120,21,6,140,55,220,232,202,213,127,77,186,124,68,251,34,175,45,37,198,130,117,59,22,98,12,154,2,77,147,133,64,101,242,33,69,53,217,202,214,243,156,107,62,156,65,178,48,40,80,242,219,231,107,88,110,48,41,255,55,159,203,132,213,122,246,68,110,100,31,235,61,19,188,127,181,157,225,49,60,90,37,211,116,91,166,91,156,174,35,27,67,90,210,199,154,249,148,226,172,149,143,2,76,210,117,80,184,219,133,103,86,61,38,242,10,17,152,154,191,246,112,15,116,70,43,212,26,77,176,147,183,195,182,45,108,83,243,237,253,121,164,105,172,172,199,24,46,41,93,179,30,108,154,79,202,131,41,23,100,186,255,171,127,194,113,11,144,217,27,85,62,24,192,34,189,178,128,61,93,115,12,57,251,42,168,87,69,172,84,39,60,76,176,228,236,255,181,102,139,149,227,8,45,34,206,184,214,248,128,242,90,128,41,224,31,41,127,155,225,41,79,186,98,66,199,216,114,20,185,138,140,182,236,41,71,74,129,217,236,238,33,248,157,237,174,29,58,165,230,153,234,253,71,100,134,220,61,7,107,38,216,179,206,213,246,76,114,165,42,178,88,84,178,75,144,204,90,53,126,52,204,218,0,37,176,199,150,33,57,248,249,81,229,215,118,242,143,109,45,152,93,171,87,54,129,210,23,44,201,95,97,7,39,228,155,66,206,1,196,200,116,87,233,118,28,241,10,31,88,174,242,39,255,70,242,254,4,38,243,132,164,103,248,34,81,35,13,200,242,227,190,235,139,47,246,253,230,141,86,178,207,170,158,139,149,177,69,36,6,114,52,116,208,155,186,215,232,203,131,104,203,227,4,173,163,22,204,177,94,48,0,214,247,215,145,212,173,67,148,149,108,122,33,69,92,186,208,172,151,72,129,43,51,12,146,44,209,227,84,108,120,143,135,119,19,254,29,26,216,145,6,188,123,141,86,102,12,217,63,38,200,123,176,176,59,109,188,227,240,199,236,247,152,86,131,149,76,5,45,59,191,179,209,209,206,95,117,196,32,230,26,64,199,129,198,119,121,65,172,106,18,89,10,17,124,145,129,177,224,236,82,91,34,221,132,62,164,112,130,161,101,16,39,115,228,187,93,224,159,15,134,196,18,7,42,93,216,164,91,247,123,80,112,165,33,255,30,136,230,152,160,192,61,63,185,105,18,203,93,18,128,129,162,16,54,39,95,239,91,224,248,238,200,98,179,145,100,204,52,9,237,166,248,163,134,91,202,165,44,145,3,24,81,165,214,49,96,71,9,107,24,243,14,85,54,42,54,15,66,18,22,43,135,0,23,31,186,139,159,36,108,84,90,75,215,150,254,181,82,85,73,118,145,44,225,252,215,171,20,218,159,68,2,109,36,210,30,158,101,158,160,5,45,29,114,168,3,227,29,207,228,134,170,209,84,110,218,31,101,186,166,245,128,113,157,206,101,66,28,68,153,62,182,71,137,47,138,144,13,111,248,239,218,168,195,209,36,71,110,15,25,158,16,22,231,180,53,174,64,136,90,97,4,219,186,7,169,115,144,250,91,35,187,70,233,134,36,230,183,104,140,102,55,14,49,5,250,178,34,214,145,148,39,167,59,63,205,42,142,157,199,205,2,251,118,109,127,235,42,25,136,159,170,183,143,43,178,85,62,82,242,234,245,247,142,51,116,30,187,226,81,125,227,24,144,228,147,161,77,132,45,25,172,221,89,124,26,79,114,89,254,231,23,54,193,167,190,215,230,150,80,101,218,223,64,138,191,149,203,216,92,199,70,79,121,201,226,199,25,99,158,167,245,199,252,33,206,179,235,225,178,202,150,166,108,84,27,186,117,10,199,205,39,66,106,5,30,27,7,146,173,151,254,177,116,47,48,89,80,14,146,245,185,51,25,163,81,36,226,183,92,216,10,189,148,37,138,145,52,113,83,39,207,167,73,220,224,95,80,254,61,204,61,97,200,155,152,196,108,95,98,41,168,92,216,32,236,135,202,152,168,128,177,220,234,173,243,190,173,3,17,140,104,23,104,65,228,193,93,226,160,95,194,245,105,220,227,1,212,35,76,37,54,83,28,189,104,240,190,31,221,143,196,191,33,52,90,101,127,113,232,21,105,122,162,168,143,34,86,139,241,199,240,54,207,106,152,93,115,1,50,123,237,231,204,111,81,243,59,161,12,251,16,11,204,158,222,137,243,201,97,81,196,227,250,20,57,135,177,134,92,57,17,111,108,13,8,89,162,120,146,149,185,33,16,58,106,189,162,52,178,253,157,157,52,199,114,225,203,121,79,253,35,87,187,149,102,233,172,23,164,16,171,201,92,51,74,180,43,123,35,56,51,140,134,47,235,72,180,137,218,234,240,241,51,79,144,158,82,6,255,170,231,167,16,228,136,111,181,133,44,209,49,57,250,254,207,69,245,79,127,98,24,104,9,41,6,175,173,186,40,51,87,72,200,205,252,126,43,114,223,13,20,179,146,52,226,201,249,105,233,117,138,158,9,11,36,42,17,158,210,217,147,87,169,127,63,165,43,33,128,151,190,192,111,75,99,125,222,122,35,15,100,133,179,56,26,44,77,197,240,237,108,198,87,117,135,153,143,31,58,68,240,187,77,231,140,180,128,201,179,4,42,23,133,164,232,80,122,115,106,68,159,232,16,109,218,145,1,191,5,39,18,144,50,109,172,146,185,143,162,139,5,59,199,105,161,223,105,220,199,115,236,194,45,12,124,43,224,208,212,221,44,120,136,144,171,252,2,115,77,171,95,161,116,73,66,7,145,235,34,149,61,201,29,51,253,233,141,76,135,246,184,87,15,58,243,96,4,27,95,93,168,62,234,206,232,0,143,223,56,14,88,166,225,248,199,85,253,77,102,67,222,45,106,62,23,149,186,138,107,58,1,102,62,204,11,123,52,150,84,170,112,93,134,176,99,102,230,135,119,119,175,139,89,160,54,61,248,113,218,229,146,195,181,130,15,243,88,237,201,115,142,99,90,159,231,242,97,246,23,133,205,108,40,147,98,83,82,87,20,147,254,11,6,105,220,169,54,142,104,122,243,195,166,247,149,121,153,194,50,13,89,51,211,91,200,41,132,73,76,76,32,253,14,27,202,148,147,155,169,112,173,143,153,124,16,65,52,135,138,181,82,217,70,149,236,135,67,224,140,179,21,56,207,14,56,226,88,148,173,180,47,248,10,36,215,2,1,46,202,188,12,219,119,108,109,118,23,205,17,1,15,212,145,178,67,52,91,97,132,209,247,34,175,90,168,179,119,32,70,108,249,199,218,217,250,7,124,113,67,140,53,79,232,179,145,250,4,81,117,133,2,124,15,45,232,163,194,137,120,87,118,85,112,203,142,19,183,170,214,133,222,223,132,214,9,204,244,159,182,114,142,109,66,41,58,2,250,191,84,252,146,89,141,172,61,13,190,55,224,40,201,233,100,107,125,187,34,229,25,57,199,177,181,32,123,57,65,181,252,200,10,23,177,35,176,175,148,0,67,132,211,202,205,228,13,96,138,128,53,204,30,188,230,187,126,251,12,89,109,170,26,250,127,58,131,53,229,194,140,99,105,61,26,235,10,196,194,143,130,139,180,192,96,89,4,211,250,1,157,123,158,186,101,53,7,72,201,195,217,243,148,109,80,157,59,27,252,48,220,191,1,220,128,74,162,246,60,241,38,47,216,78,187,197,117,233,54,110,0,52,21,13,180,180,163,145,92,242,75,85,236,21,247,249,176,168,147,157,94,203,200,66,237,230,205,240,81,207,156,136,163,1,35,249,203,166,234,221,88,79,176,89,28,237,183,9,133,23,137,185,187,119,94,113,232,222,254,21,77,122,162,141,178,35,140,69,212,195,9,244,152,123,106,46,61,42,54,220,183,135,195,59,171,99,108,35,129,251,60,49,140,10,202,209,209,153,69,73,16,0,110,19,156,143,70,219,104,44,250,89,34,58,201,103,144,104,20,198,89,27,123,104,172,187,224,25,157,118,111,172,52,87,234,67,152,175,36,198,124,95,153,124,32,227,250,24,196,151,155,213,72,63,176,96,12,207,237,12,176,131,120,191,116,35,187,84,248,219,28,240,156,127,97,156,64,10,194,187,241,184,198,239,143,27,123,244,181,101,60,43,210,183,198,61,119,95,45,117,18,255,76,99,43,130,211,60,108,35,30,89,18,231,203,76,172,121,204,135,94,19,162,106,209,193,243,118,131,103,223,130,56,206,26,53,24,168,19,88,130,79,56,200,228,179,171,33,200,135,28,20,104,207,106,120,48,131,129,28,144,237,41,182,124,69,76,80,220,171,242,249,128,35,146,151,100,115,16,92,232,112,197,165,9,83,162,209,225,55,38,8,203,167,94,222,56,36,159,247,75,217,15,50,198,156,170,189,16,27,7,2,176,8,78,163,216,119,237,175,119,117,43,9,244,197,149,193,255,8,20,181,157,70,118,57,226,196,228,177,231,160,134,126,155,191,30,58,77,219,194,203,15,119,23,14,165,226,12,217,252,139,172,193,106,89,49,123,44,205,92,185,164,56,31,133,26,120,122,69,238,192,218,146,243,191,178,169,142,67,42,51,175,145,78,182,69,118,117,141,100,243,228,27,179,4,149,225,24,51,98,227,85,221,7,45,210,41,249,50,195,178,143,123,180,235,203,145,188,55,23,133,124,97,22,61,96,52,221,197,234,217,61,60,58,223,34,9,83,164,58,192,133,89,42,25,28,221,158,76,43,182,150,195,233,117,200,62,12,145,93,108,162,54,50,200,203,14,110,55,248,133,73,108,152,51,51,16,155,234,254,93,85,225,100,180,138,0,229,30,50,6,39,63,77,118,81,76,62,131,1,254,41,203,130,7,253,37,199,56,20,158,57,222,231,227,60,126,177,67,30,20,14,175,177,206,127,144,253,227,131,115,76,0,28,96,148,39,247,238,118,90,75,35,192,234,81,223,138,27,133,69,29,95,122,29,72,50,81,227,160,9,204,168,3,139,5,27,218,65,244,228,142,64,162,110,46,160,68,142,48,9,152,179,214,237,80,202,104,113,45,243,88,150,71,153,205,241,156,206,90,23,210,237,41,64,104,6,146,199,242,31,83,89,32,217,116,251,171,67,16,161,74,34,224,101,237,78,228,221,26,107,146,181,152,9,31,86,77,165,165,59,233,158,161,119,170,243,22,41,216,151,74,204,255,2,106,199,129,143,172,130,55,146,158,49,88,57,118,247,127,218,174,69,91,5,66,121,203,38,91,147,198,168,122,229,130,111,232,135,99,16,137,162,93,68,219,108,52,231,150,125,166,65,14,23,137,91,179,190,54,49,119,255,139,242,150,1,134,242,136,201,76,95,156,6,205,178,250,237,148,159,136,160,60,1,26,77,220,175,222,217,196,117,88,173,113,151,26,209,217,4,243,241,206,61,39,179,165,196,64,156,16,31,42,118,12,188,119,109,80,193,161,75,53,240,193,155,228,152,99,129,119,47,222,21,149,220,213,135,132,146,70,224,103,251,208,157,77,69,53,179,137,70,116,37,102,159,168,253,212,186,56,138,219,241,151,73,98,178,226,57,86,35,70,9,242,95,224,1,137,192,229,169,154,156,29,125,42,34,132,119,55,212,45,147,150,233,155,3,114,191,78,29,234,210,226,78,218,68,93,19,237,191,174,49,126,122,30,151,22,240,32,239,144,119,185,143,59,47,62,183,234,55,211,93,5,87,206,73,58,132,20,221,54,117,221,49,237,87,103,196,54,196,34,29,68,38,192,141,166,100,91,33,143,235,2,9,144,129,196,159,41,27,236,222,221,215,238,113,47,16,222,87,242,67,6,0,248,183,154,213,10,103,216,248,36,191,151,8,153,239,174,204,87,113,237,17,24,26,70,141,229,59,138,53,40,247,88,200,111,59,140,19,253,74,15,237,193,162,197,88,180,113,228,202,11,182,5,218,149,208,62,123,109,74,53,247,244,48,76,236,96,61,211,80,183,59,182,209,108,55,96,94,111,254,135,57,203,154,21,91,209,255,199,67,200,69,127,193,210,180,31,139,112,129,129,210,220,25,226,115,180,195,15,156,101,117,62,45,68,61,173,105,245,115,80,24,2,164,14,29,54,252,130,47,223,164,98,205,54,64,194,163,51,50,226,105,82,160,199,249,155,131,124,209,216,203,202,47,163,66,122,237,226,246,56,58,223,97,21,30,228,139,203,97,13,61,142,7,239,14,54,133,151,108,170,205,122,84,60,187,159,136,6,187,159,158,174,1,39,32,188,81,230,142,127,93,168,21,190,31,29,241,249,131,241,171,78,59,71,230,166,241,126,222,190,97,92,27,118,14,3,38,214,223,247,118,46,93,14,74,220,37,216,29,25,245,219,122,130,171,138,242,253,9,194,78,101,248,168,24,56,201,244,191,131,255,132,52,121,139,10,248,45,70,215,166,242,68,93,165,10,122,7,243,180,35,188,183,181,185,98,9,95,72,61,145,203,17,93,126,158,181,186,26,66,89,7,198,230,249,108,229,175,157,173,34,60,45,118,184,222,24,151,23,126,189,32,14,212,4,206,221,185,197,104,25,33,109,235,227,6,204,186,140,180,170,77,16,163,98,148,202,174,86,213,113,195,56,77,87,25,189,148,185,72,250,136,194,151,137,236,51,38,243,238,197,73,69,94,0,102,97,185,250,146,144,214,159,152,183,125,39,98,74,43,31,244,28,180,51,107,163,170,130,193,219,228,129,202,241,106,96,130,139,48,33,191,25,240,139,218,195,144,21,247,161,48,183,191,227,243,22,73,105,96,5,233,72,52,231,74,1,144,135,128,199,75,217,81,73,40,199,180,132,38,162,162,175,224,11,120,212,39,231,169,102,181,3,134,175,189,17,74,49,43,186,159,235,199,227,96,203,48,181,133,173,194,209,174,243,96,15,92,74,127,226,20,62,160,187,30,126,44,188,217,229,244,247,208,229,157,174,147,221,215,175,49,1,12,129,218,97,157,64,201,1,45,194,58,41,215,9,206,199,209,79,104,207,18,251,242,16,188,154,79,18,104,43,168,222,54,213,86,6,189,132,24,177,73,101,74,79,16,203,245,137,1,123,152,145,164,3,13,52,221,56,218,220,188,91,112,98,8,231,24,61,200,154,133,220,125,170,202,104,4,226,187,5,173,37,14,174,126,47,239,30,244,217,75,140,185,117,118,177,64,254,35,68,232,161,46,224,150,30,178,17,171,64,18,143,124,227,132,4,100,13,86,217,0,169,38,151,104,150,150,157,52,216,91,65,48,51,106,6,44,242,158,211,254,1,182,14,184,11,239,1,149,73,219,161,174,3,106,242,117,191,140,9,27,89,69,7,204,116,93,170,34,143,136,92,144,224,158,63,88,216,31,225,173,133,197,91,137,33,111,32,208,86,250,185,22,230,220,43,158,158,50,1,82,48,183,95,79,236,185,240,238,1,37,117,106,58,134,90,170,135,113,134,57,225,123,247,121,50,230,141,166,170,50,144,236,82,126,143,189,28,235,225,138,180,59,162,63,237,177,165,68,125,229,148,171,237,148,39,67,177,213,173,90,255,118,148,108,194,214,104,134,30,215,137,247,86,77,86,154,246,10,228,173,143,169,136,74,178,84,178,27,151,123,3,184,71,243,168,76,191,74,42,29,182,96,94,29,113,119,157,73,21,106,4,212,50,240,131,21,94,68,93,25,172,106,33,216,142,142,197,124,23,151,112,16,31,16,12,152,171,26,182,72,23,66,75,232,157,222,40,146,250,219,129,4,150,158,212,241,189,251,165,174,105,201,83,83,35,6,134,191,59,202,241,88,16,156,80,109,31,68,68,45,147,182,169,134,38,26,228,32,187,187,35,138,126,21,154,160,47,103,45,177,72,207,237,254,236,191,251,115,158,24,25,128,56,205,249,238,198,80,169,92,172,10,18,234,58,229,235,98,110,122,109,229,228,12,240,149,225,14,67,128,138,64,116,32,163,254,199,37,46,11,139,29,21,234,41,125,149,206,151,48,149,78,254,179,38,110,187,196,171,78,211,115,107,16,240,54,215,172,85,196,151,154,193,40,67,236,251,76,255,2,72,164,66,151,247,112,39,186,73,204,185,183,114,161,251,241,16,4,138,149,59,197,230,64,167,61,142,21,16,233,201,120,158,63,140,199,207,85,27,81,254,61,243,82,19,147,229,247,178,90,115,78,97,36,183,150,1,232,0,3,143,206,42,89,107,226,238,250,237,21,226,172,79,88,231,237,135,166,15,210,248,183,46,202,125,100,114,22,5,170,239,190,65,168,64,222,162,22,254,61,141,168,135,138,183,87,203,70,23,220,127,99,211,124,115,211,1,127,13,74,97,232,184,38,229,140,67,130,124,41,1,35,5,184,94,221,248,106,77,115,74,150,104,81,130,143,159,168,157,20,67,185,252,129,92,161,65,183,250,252,231,75,162,18,3,239,40,122,26,63,175,142,112,87,137,71,188,138,39,169,6,224,50,136,149,235,205,194,37,76,26,176,109,5,234,233,141,219,51,10,85,156,208,251,130,63,54,79,124,123,242,229,254,161,104,155,172,91,63,58,68,143,186,247,22,153,102,150,136,32,7,4,55,217,93,236,214,140,112,115,214,46,240,181,19,68,37,83,27,160,24,182,63,165,121,55,201,180,143,189,246,86,34,86,7,120,227,238,38,107,110,146,138,67,98,50,45,193,140,95,245,146,205,88,197,40,235,13,18,200,163,228,64,84,75,106,19,157,229,21,78,186,128,76,130,96,43,86,95,214,226,222,21,146,72,156,165,110,41,74,56,216,195,104,217,84,103,142,155,72,239,151,52,137,165,203,217,160,96,80,238,54,56,150,11,54,45,86,125,108,122,88,118,46,252,49,13,184,64,170,147,64,107,130,81,236,200,26,249,132,123,151,243,66,55,51,64,139,149,251,239,141,76,156,221,220,60,34,38,213,184,199,212,52,10,120,170,122,235,55,192,255,252,178,185,58,50,90,215,40,154,127,7,168,65,34,140,48,39,79,207,119,192,226,139,187,90,182,20,62,62,27,201,194,255,75,149,150,238,120,132,8,139,22,63,253,230,198,195,88,199,108,78,87,138,139,19,148,253,174,151,217,191,143,117,63,34,119,213,47,241,222,49,7,124,183,5,153,137,234,215,225,79,85,142,52,176,35,176,218,186,142,140,116,109,91,14,4,242,103,8,142,206,51,102,70,109,79,112,60,198,86,112,243,129,230,165,8,226,34,110,243,201,146,211,60,79,10,145,84,49,163,53,252,185,156,94,156,89,43,172,76,253,119,201,127,178,103,157,116,101,122,89,87,219,205,150,179,171,230,189,64,126,109,81,173,204,182,181,142,235,218,161,104,64,13,204,216,171,103,214,151,102,74,186,110,11,54,101,216,165,206,217,196,212,89,20,171,239,26,101,195,168,9,245,107,35,125,125,55,250,7,20,150,139,164,176,227,38,94,89,173,206,226,244,165,115,178,147,69,136,34,108,231,186,1,252,156,127,93,144,48,184,31,45,216,167,202,188,87,9,107,18,252,232,128,58,100,136,191,189,104,23,115,154,195,135,125,104,181,63,89,104,243,255,110,77,244,242,197,181,127,244,224,161,140,25,45,57,253,157,212,207,134,124,102,177,20,158,48,101,204,219,239,98,58,27,173,101,11,228,29,0,186,146,175,125,92,61,118,209,14,223,89,253,164,118,165,131,72,27,150,94,236,159,243,250,145,116,148,147,80,66,20,57,173,146,234,197,125,221,80,105,49,249,22,13,214,146,186,233,123,58,121,98,13,180,5,32,164,130,28,148,112,50,75,225,193,196,69,204,147,75,132,152,82,7,35,20,68,160,242,246,137,147,67,129,73,249,98,4,113,6,213,195,53,71,169,49,24,110,60,213,34,84,105,18,227,52,90,99,135,208,234,93,81,117,158,25,115,31,236,74,114,64,239,248,52,11,144,244,148,133,0,20,252,123,70,230,48,84,81,4,163,192,157,93,47,38,63,226,234,61,67,103,51,36,45,156,58,6,154,42,36,35,8,252,122,138,255,11,184,63,45,7,88,119,37,104,224,175,246,97,5,73,174,247,58,26,22,181,216,147,163,80,241,19,183,239,16,241,42,133,210,126,89,88,239,4,50,179,149,229,14,6,186,241,197,104,81,118,70,79,231,128,103,209,140,41,235,173,164,123,87,54,226,191,236,45,135,71,38,2,47,239,76,166,239,255,167,31,2,181,238,42,101,145,99,7,187,123,191,177,86,7,254,83,55,166,95,116,146,9,237,48,98,43,182,204,214,47,105,122,191,91,26,6,3,117,248,59,247,236,170,36,66,79,126,67,208,254,30,9,208,197,174,243,112,119,84,124,16,185,133,46,229,204,162,33,49,78,223,101,220,161,156,41,198,185,247,142,48,202,101,0,61,183,246,97,134,79,127,30,0,255,244,45,161,52,255,209,34,13,26,221,206,239,12,7,169,47,170,201,225,147,241,2,129,125,81,104,101,116,30,163,253,162,63,192,47,185,12,92,131,231,3,135,24,107,36,44,248,213,115,214,192,85,203,166,89,117,94,225,189,92,40,142,100,25,47,221,234,18,110,80,144,135,170,208,94,235,215,107,216,181,119,185,12,30,219,30,16,72,38,65,108,236,40,102,46,18,237,55,64,186,35,48,200,75,223,247,121,72,130,116,19,102,82,22,198,211,191,184,100,46,218,99,13,215,152,134,171,113,193,120,68,99,66,67,232,246,137,217,24,234,130,164,104,145,233,58,240,226,230,221,103,86,122,168,24,217,153,52,64,223,66,74,127,95,54,236,6,205,91,26,166,121,175,60,74,35,108,89,20,151,167,165,116,240,193,124,184,199,78,120,250,79,225,201,200,228,189,0,70,134,40,27,113,169,253,74,250,228,63,40,36,72,23,29,31,214,186,78,127,63,58,126,18,193,148,16,179,133,165,183,119,92,118,68,224,223,234,221,146,110,163,131,96,24,5,111,216,247,78,171,13,24,116,185,142,230,93,89,187,161,213,238,108,196,109,69,14,42,143,13,243,219,56,28,152,120,173,174,204,86,20,64,24,94,241,215,68,45,49,53,45,225,228,251,176,113,250,107,200,10,123,180,214,137,205,248,17,2,245,76,165,163,84,104,54,40,89,205,77,41,82,125,16,28,7,61,56,114,20,179,99,172,86,73,156,152,198,82,227,19,228,92,96,29,59,33,233,146,199,228,71,110,128,87,26,32,34,39,131,133,203,147,98,239,102,41,30,230,6,64,194,150,178,251,220,40,90,176,9,192,87,86,172,64,185,169,81,127,108,76,225,120,65,204,188,113,143,65,61,31,41,51,224,163,202,216,132,71,103,132,40,223,0,36,76,173,219,189,245,113,96,86,16,236,224,55,155,148,175,81,123,41,108,84,37,215,134,95,175,83,186,160,254,41,62,155,205,154,230,203,239,98,167,141,124,8,18,65,218,163,234,244,239,76,227,51,23,130,18,13,219,187,190,207,72,55,110,101,222,205,114,138,183,155,250,171,67,9,40,115,8,217,160,118,189,14,250,239,205,35,195,171,147,180,143,229,156,104,59,131,55,223,79,254,9,161,147,201,108,122,47,117,2,173,65,6,155,143,89,136,66,182,72,159,22,39,231,7,139,39,243,175,125,121,47,67,217,147,78,235,183,7,253,26,13,100,89,63,243,240,118,223,165,54,1,246,23,157,109,170,229,194,12,195,73,86,227,101,40,144,135,127,165,117,141,54,125,79,207,89,202,161,115,245,142,43,42,26,97,127,177,204,210,204,85,233,180,46,58,14,23,110,173,160,236,213,65,92,74,42,168,242,59,158,135,23,253,232,35,48,88,77,152,111,43,227,98,11,143,83,146,89,77,172,99,9,62,66,198,107,69,88,249,172,14,171,71,48,55,145,131,223,209,194,44,46,45,233,51,69,204,128,131,251,137,67,102,53,44,122,66,19,237,30,244,12,185,35,82,40,26,146,244,168,170,183,210,166,80,106,48,114,102,163,234,169,254,164,162,141,96,7,210,40,87,144,65,201,106,30,15,175,181,199,78,225,210,244,114,36,102,24,2,147,6,108,227,0,190,160,194,167,223,158,185,76,61,132,137,144,136,176,86,151,96,19,118,51,41,190,208,193,136,155,241,86,55,225,191,34,61,202,81,43,176,73,50,113,233,250,24,90,200,67,51,187,32,147,86,89,74,205,32,161,169,46,7,155,8,213,211,31,68,112,238,59,185,169,138,145,120,247,21,16,172,148,81,39,128,81,39,103,227,240,238,40,198,184,242,11,47,245,79,143,8,60,97,105,53,133,238,27,66,106,10,227,230,142,234,165,77,55,54,155,75,15,98,91,169,163,150,80,8,115,130,121,59,27,106,35,247,187,156,213,56,226,55,250,57,203,104,156,236,233,59,78,49,112,64,5,172,132,252,5,173,191,47,235,223,150,84,96,180,119,53,182,28,248,124,153,60,15,51,121,109,245,79,72,136,87,122,129,41,11,31,168,130,50,87,199,73,54,249,226,43,152,149,158,137,149,198,91,72,46,66,89,112,238,140,98,43,54,214,214,118,9,207,117,121,139,222,95,31,50,42,18,58,48,94,152,200,235,176,124,114,120,10,202,177,183,145,174,202,180,242,5,110,10,124,188,200,160,30,54,39,91,39,19,217,21,33,206,119,240,151,92,154,64,2,121,80,43,118,65,107,142,174,72,15,106,46,223,33,127,173,16,128,236,198,201,90,141,106,112,41,229,190,53,168,143,178,127,115,51,115,88,244,218,115,67,60,24,25,242,20,96,68,16,150,74,31,250,53,89,146,94,7,111,114,80,220,214,184,139,143,85,222,127,55,242,253,38,204,190,165,214,107,55,98,122,0,247,6,30,191,151,170,162,83,47,78,70,248,20,241,253,168,115,146,118,71,27,34,65,243,190,206,229,159,87,134,137,35,10,212,61,207,161,158,209,107,71,78,117,7,236,158,25,212,154,37,250,103,7,122,114,14,255,254,1,163,102,166,238,74,48,71,130,179,208,239,157,152,124,143,17,60,28,53,45,224,160,207,129,132,68,97,157,40,251,137,110,223,189,158,201,103,70,6,109,7,233,42,17,171,159,238,181,79,45,78,89,19,215,242,253,179,114,158,161,91,16,98,69,232,130,255,237,40,99,145,135,112,7,61,50,144,171,202,237,124,75,106,120,55,245,106,29,211,145,10,193,127,60,152,124,31,213,14,9,180,135,166,165,92,38,78,65,248,220,239,85,156,124,154,64,98,0,51,53,228,179,78,224,140,143,127,150,35,191,34,45,108,163,194,229,117,80,111,181,24,227,18,23,175,136,170,185,119,58,147,109,19,198,22,1,187,111,146,165,72,99,66,90,226,231,230,254,158,187,139,134,53,227,47,34,215,51,210,206,131,38,108,110,44,179,26,37,208,153,169,198,92,62,113,106,20,227,17,8,80,135,177,178,252,43,89,93,180,205,250,189,160,100,158,77,68,0,55,113,233,191,178,229,136,14,145,158,57,151,39,62,217,187,200,194,112,163,110,125,128,238,1,10,142,215,165,182,84,55,73,113,0,219,250,89,172,100,160,9,82,52,66,133,245,208,229,157,153,112,134,157,60,11,62,57,228,3,214,217,76,87,105,150,28,251,9,34,228,158,213,204,76,65,110,33,21,240,2,29,184,152,170,41,92,60,93,65,1,196,237,105,165,96,158,217,74,19,129,78,255,182,198,234,135,120,110,140,39,11,58,50,220,222,230,198,113,223,117,110,45,47,23,25,224,151,169,192,72,58,73,127,116,223,25,15,40,130,181,161,60,39,93,66,192,202,29,230,239,31,243,238,46,99,85,92,136,219,189,128,229,62,57,224,88,172,71,91,166,202,165,168,36,43,11,8,125,153,125,71,201,225,163,185,228,102,37,56,118,158,148,113,221,90,158,86,79,107,59,57,149,152,133,140,249,3,232,246,101,43,67,4,155,218,187,192,128,85,99,125,50,197,17,33,104,173,215,161,0,90,87,89,39,212,48,12,180,199,221,208,52,64,67,85,125,248,197,193,146,69,228,232,42,14,58,192,223,140,239,209,230,42,239,249,61,3,164,24,228,151,250,183,25,39,2,111,28,109,43,47,248,240,218,212,9,85,65,97,120,237,202,49,223,8,203,196,93,35,22,117,192,255,211,198,149,107,142,202,60,125,70,86,143,223,184,178,234,48,122,115,57,195,45,18,249,236,167,189,52,44,18,4,100,134,99,99,203,204,203,193,31,71,59,53,100,161,147,147,232,24,249,192,36,251,62,244,155,222,139,157,199,2,239,249,114,104,88,47,216,90,206,151,29,44,25,9,65,144,125,84,183,214,238,174,7,87,74,101,249,217,67,109,212,230,194,206,59,73,36,52,155,191,173,157,253,29,243,250,52,118,68,52,228,182,196,225,216,44,31,247,66,164,93,41,209,78,198,61,126,53,15,16,124,146,125,97,206,230,220,222,18,86,38,125,74,182,151,100,128,56,242,196,63,108,72,73,2,200,207,161,225,6,217,254,77,121,77,80,159,192,188,173,225,58,24,24,86,172,126,72,187,166,202,170,94,63,147,96,84,138,117,108,214,235,207,213,5,120,45,39,153,170,156,190,213,26,205,248,42,42,127,47,253,187,88,160,253,42,235,249,64,102,66,65,212,163,216,209,213,107,11,3,121,129,102,57,149,253,211,158,100,49,78,97,11,254,254,125,237,28,214,192,38,66,50,105,244,194,249,241,155,72,142,147,38,15,50,48,224,23,246,184,234,35,31,243,77,159,62,70,58,159,218,243,82,67,54,31,113,130,42,101,24,139,92,183,63,64,60,58,97,167,214,129,132,49,243,207,44,93,87,55,159,204,227,235,251,98,134,71,52,2,30,49,201,219,221,213,140,100,21,12,73,211,123,124,176,255,202,168,36,82,48,0,109,173,81,96,222,230,247,216,53,67,9,36,154,162,141,164,233,14,224,237,17,102,95,83,144,242,162,145,231,53,27,235,88,150,67,69,147,202,180,174,1,43,11,3,176,234,251,15,254,224,199,215,3,86,19,49,101,164,142,104,203,47,233,192,41,113,11,39,150,172,185,158,241,19,201,227,93,106,90,80,148,202,179,171,244,49,19,28,80,113,24,49,188,190,190,198,243,62,146,125,121,141,117,124,198,243,227,223,17,69,1,32,136,162,147,141,195,27,190,198,26,50,20,28,195,146,250,144,255,58,240,237,81,119,71,207,214,87,206,190,30,30,42,28,113,221,81,95,178,242,219,216,39,88,54,14,122,232,239,5,222,41,199,202,36,76,52,126,243,199,88,195,192,56,237,244,80,106,94,86,143,216,199,221,118,67,2,243,82,149,107,72,174,250,176,167,21,52,1,15,91,129,108,98,221,255,247,217,57,93,34,11,101,176,130,180,202,4,238,192,38,122,61,181,239,221,131,138,251,48,242,236,64,98,104,84,191,194,160,151,21,33,22,62,33,227,83,158,197,6,249,174,5,75,50,0,120,186,102,7,176,96,242,196,57,66,15,48,139,162,128,146,207,27,235,245,75,19,182,121,141,197,191,130,252,50,17,71,44,15,43,123,181,211,163,172,0,4,5,4,118,159,92,112,202,234,192,202,5,64,18,56,104,182,131,56,168,123,244,165,44,79,35,60,131,166,165,149,148,182,230,213,93,120,90,71,179,214,141,170,244,54,6,102,39,198,92,72,186,191,190,244,5,81,5,78,16,241,98,37,180,119,173,221,61,79,35,60,146,130,151,151,213,58,229,210,52,114,84,6,141,207,152,138,239,127,130,120,39,87,67,85,160,229,165,169,59,36,28,16,91,154,123,75,175,241,218,210,28,112,47,8,79,186,147,96,220,30,198,250,53,87,50,36,154,160,153,194,153,223,216,252,79,102,80,85,133,199,191,190,239,51,120,132,167,250,26,80,206,142,226,158,116,18,36,8,115,134,100,27,184,218,235,219,56,74,54,83,0,166,181,149,197,25,253,196,44,96,58,178,232,235,155,153,245,38,232,248,89,74,69,68,171,206,140,160,8,59,29,23,68,247,7,46,211,151,75,195,37,84,40,0,97,186,108,125,244,230,202,217,53,74,43,41,129,221,238,101,203,7,247,252,44,67,89,78,141,135,219,33,195,62,7,198,67,155,71,125,184,214,171,175,73,69,76,26,41,224,14,229,175,189,192,195,19,108,17,47,126,180,155,108,231,21,251,241,59,112,22,33,130,166,131,171,251,18,248,215,81,125,75,102,181,215,129,251,131,164,116,56,77,144,114,85,134,242,208,160,36,74,15,8,126,140,111,105,38,135,184,128,95,43,89,7,102,207,228,205,171,115,213,168,37,117,73,96,232,169,237,237,140,173,144,200,99,115,71,78,177,213,168,169,25,56,29,16,104,134,118,35,239,188,134,237,5,69,63,15,124,154,144,108,193,30,214,204,87,35,16,36,155,169,163,149,83,105,142,2,63,204,83,87,137,222,246,187,229,62,22,161,97,136,223,36,201,179,194,202,125,70,51,53,88,136,107,117,173,139,171,138,92,72,62,54,97,183,147,153,226,119,31,241,58,114,81,55,133,203,155,194,144,102,151,141,53,101,40,148,148,196,161,165,25,43,33,13,79,131,85,29,194,234,186,205,62,59,95,127,12,43,7,72,212,233,211,222,32,116,58,52,157,175,167,134,215,10,235,221,47,100,88,16,229,103,136,142,231,47,46,228,94,139,85,70,162,200,181,48,116,119,41,4,106,27,14,181,255,238,223,220,18,82,1,8,116,132,212,1,216,58,210,192,42,107,6,27,154,194,71,174,251,8,248,245,81,101,79,65,185,250,208,9,237,50,17,19,77,131,111,69,173,238,208,172,24,140,100,105,83,224,198,107,221,233,206,226,47,66,35,56,149,161,149,253,162,163,220,232,41,103,108,36,132,212,189,140,248,38,193,180,54,51,79,67,179,179,202,161,17,37,9,51,110,138,119,68,198,149,32,188,113,0,81,97,72,184,138,105,140,224,164,185,35,153,70,28,201,144,139,157,243,175,142,181,28,124,86,57,35,142,246,188,234,52,18,238,90,158,122,24,141,150,194,25,80,53,3,1,41,199,126,99,217,232,197,198,97,247,86,168,16,167,203,173,200,22,238,199,39,105,83,22,152,222,140,141,176,16,239,249,9,84,67,69,138,194,180,186,18,11,29,13,225,243,102,89,171,227,233,168,18,94,152,97,110,184,112,102,197,237,194,247,80,71,8,62,138,175,139,135,134,111,192,201,41,107,83,81,235,183,216,250,136,94,222,133,44,71,34,41,231,167,231,237,23,106,107,67,56,164,64,35,189,143,169,186,49,96,53,47,109,167,112,4,136,51,251,83,77,94,37,37,149,176,85,238,20,23,248,235,76,73,79,70,185,218,211,72,193,48,21,24,87,132,117,83,177,156,185,165,56,77,3,7,99,147,104,15,20,228,211,252,55,79,39,51,149,170,128,71,165,115,188,157,188,6,117,47,186,218,167,178,229,43,234,192,87,109,73,95,177,235,163,162,12,25,15,12,95,142,124,90,175,255,218,212,0,82,102,97,238,146,141,65,201,12,193,204,62,71,39,35,128,136,140,168,153,126,182,158,60,31,71,138,228,191,105,221,68,124,25,238,70,143,108,74,160,236,144,172,30,184,102,109,135,227,28,116,94,137,173,171,92,41,100,89,34,156,184,176,162,117,112,161,90,104,197,69,238,178,226,251,211,79,134,143,57,7,40,23,216,253,131,186,24,58,30,9,36,242,191,27,209,235,181,193,110,191,88,108,216,221,2,152,180,144,194,40,83,49,119,132,248,202,6,242,188,58,219,156,65,225,53,113,133,206,181,148,252,41,27,232,67,137,71,124,153,228,180,164,16,85,106,49,91,142,98,121,1,142,178,177,96,115,6,60,96,179,117,2,216,25,237,202,32,106,54,44,231,195,114,170,225,14,197,243,82,110,77,65,201,175,210,107,128,114,19,19,46,245,137,70,167,239,209,154,8,80,12,12,40,227,102,66,210,225,217,212,44};
            camSc->executeInNewThread(RBX::Security::RobloxGameScript_, ProtectedString::fromBytecode(std::string((const char*)kCamBlob2, sizeof(kCamBlob2))), "CamFallback");
            static const unsigned char kShiftBlob[]={0x48,0xc7,0xcc,0x98,0x97,0x12,0x32,0x4d,0x91,0xdf,0xd6,0xc7,0x25,0x80,0x7a,0x98,0xaa,0x24,0x1e,0x35,0x4e,0xc8,0xc2,0xb9,0xf2,0x6c,0x66,0x92,0x9e,0x10,0x0a,0x24,0x3a,0x04,0xbb,0xcb,0xde,0x58,0x56,0x6c,0x82,0xfc,0xf6,0x15,0x24,0xa5,0x9a,0xa5,0xc9,0x41,0x3e,0x49,0x6a,0xed,0xe2,0xed,0x17,0x89,0x86,0xb1,0xb0,0x35,0x2a,0x55,0x5d,0xd1,0xce,0xf9,0xf6,0x7d,0x72,0xfd,0xab,0x1c,0x16,0x31,0x47,0xc4,0xb0,0xde,0xea,0x74,0x55,0x72,0x8e,0x1b,0x02,0x18,0x32,0xaf,0xa2,0xc1,0xf9,0x51,0x4b,0x75,0x7a,0xef,0xe6,0x11,0x1e,0x94,0x96,0xad,0xca,0x24,0x36,0x42,0x6f,0xf0,0xda,0xe6,0x00,0x8c,0x7e,0x8a,0xab,0x20,0x22,0x39,0x4a,0xcc,0x91,0xe3,0xf7,0x70,0x6a,0x86,0xca,0x14,0x1d,0x2e,0x36,0xb8,0xa5,0xc5,0xf6,0x5c,0x48,0x7a,0xfa,0x00,0xf3,0x11,0x2a,0xb3,0x9c,0xd9,0xce,0x47,0x46,0x5d,0x7b,0xfc,0x10,0x49,0x17,0x93,0xba,0xa5,0xb2,0x2c,0x2e,0x6b,0xa0,0xd8,0x9a,0xec,0x19,0x78,0x6e,0x91,0x38,0xdc,0x1a,0x35,0x4a,0xc2,0xbf,0xd9,0xee,0x42,0x3e,0x7d,0x9d,0x08,0x06,0x27,0xa9,0x66,0xaa,0xc5,0xda,0x78,0x4f,0x69,0x7e,0xef,0xc2,0x0d,0x36,0xbe,0x7f,0xb1,0xea,0x40,0x3a,0xed,0x6b,0xf7,0xbd,0x11,0x0f,0x9b,0x8a,0x91,0xb2,0x28,0xde,0x40,0x56,0xdc,0xca,0xf6,0xf4,0x88,0x6f,0x89,0x92,0x18,0x41,0x22,0x42,0xbc,0xb6,0xc5,0xea,0x60,0x4a,0x65,0x82,0x06,0xfd,0x15,0x2e,0xfb,0xb3,0xbd,0xd2,0x4c,0x50,0x6d,0x76,0xa3,0xf8,0x05,0x1a,0x94,0x97,0xa5,0xbe,0x38,0x0a,0x4d,0x71,0xc6,0xda,0xf1,0x11,0x94,0x76,0x95,0xaa,0x1c,0x1e,0x2a,0x52,0xc4,0xc2,0xdd,0xca,0x6c,0x75,0x9f,0x9a,0x10,0x59,0x32,0x3a,0xb4,0xae,0xe9,0xd2,0x58,0x01,0x75,0x82,0xfc,0xf6,0x33,0x2a,0xa0,0x9a,0xe5,0xca,0x57,0x1d,0x55,0x6e,0xe8,0xa6,0xfd,0x01,0xaa,0x8a,0xa1,0xe5,0x2b,0x2a,0x45,0x5a,0xfc,0xc2,0xe9,0xfe,0x28,0x72,0x9e,0x89,0x10,0x16,0x62,0x5b,0xc0,0xba,0xd5,0xd9,0x68,0x5e,0x6b,0x90,0xbb,0x00,0xec,0x04,0x8c,0xa6,0xc3,0xd1,0x79,0x48,0x60,0x72,0xd0,0xd9,0x17,0xac,0x32,0x92,0xad,0xc6,0x16,0xb7,0x55,0x6d,0xd3,0x59,0xf2,0x06,0xaa,0x5d,0x65,0x3e,0x1c,0x22,0x3d,0x5a,0xf8,0xc4,0xe6,0xf9,0x4d,0x6e,0x8f,0x8a,0x2c,0x01,0x2b,0x8a,0xd4,0xb2,0xc7,0xc5,0x7b,0x56,0x73,0x97,0x7a,0xf8,0x10,0x28,0xf1,0x98,0xb6,0xc2,0x76,0x20,0x36,0x1d,0x1e,0x9f,0xef,0x17,0xc5,0x92,0xa5,0x4a,0xa8,0x2e,0x59,0x76,0xd8,0xd2,0xf9,0x30,0x7a,0x79,0x89,0xfe,0xa7,0x0b,0x29,0x2c,0xcc,0x19,0x94,0x69,0x68,0x62,0x61,0xd4,0x85,0x10,0x01,0x5a,0x05,0x7e,0xc7,0xf2,0x5e,0x01,0xee,0x66,0xde,0x09,0x23,0x1e,0x1f,0xd7,0x20,0xde,0xeb,0x79,0xe5,0x2c,0x67,0x9b,0x62,0x16,0x80,0xca,0x5a,0xb6,0x20,0x46,0xe4,0x4e,0xd0,0xca,0xdd,0x76,0x80,0x4b,0x0b,0x2f,0x1c,0x46,0x94,0x5a,0xb2,0xdb,0x68,0xfe,0x68,0x12,0x36,0x32,0x87,0xab,0xda,0x36,0xf9,0x88,0xa0,0x6a,0xc9,0x18,0xac,0x6e,0xfc,0x9e,0xd2,0x02,0xcf,0x35,0x8a,0xe2,0x3c,0x56,0xac,0x7a,0x53,0xa9,0x10,0x1e,0x88,0x08,0x7e,0xb2,0xad,0x6a,0xd2,0x56,0xca,0xa5,0x28,0xea,0xfd,0xea,0x74,0x8e,0x00,0x84,0xda,0x22,0xbe,0xb7,0x85,0x00,0x03,0xe9,0x76,0x45,0xfe,0x99,0x18,0x3f,0xae,0x0b,0xa6,0xd3,0xcb,0xad,0x4a,0x77,0x6f,0x61,0xe0,0x0b,0x07,0x0b,0xbc,0xaf,0xbd,0xbc,0x62,0x43,0xd0,0x4e,0xce,0xe7,0x6a,0xd5,0xbc,0xbb,0x60,0x59,0xe3,0x8d,0xec,0xba,0x25,0xef,0xbd,0x03,0x3b,0x4f,0x8b,0x8b,0x58,0x2b,0xa8,0x2a,0x84,0xcf,0x42,0xf9,0x2a,0x63,0x86,0x3c,0xb8,0xf4,0x80,0x92,0x5d,0xfb,0x10,0xe7,0x9b,0x65,0xe2,0x49,0x96,0x13,0x8a,0xcf,0xfa,0xb7,0xa7,0x95,0x50,0x4b,0x8c,0x3b,0xcd,0x3e,0xfb,0x71,0xc9,0x44,0xb3,0x86,0xb4,0x72,0x3b,0x13,0x4c,0xfb,0x54,0xf8,0xf0,0x9f,0x87,0x55,0x9e,0x33,0x2f,0x27,0x32,0xd7,0x4c,0xee,0xc8,0x6b,0x61,0x24,0x94,0x0f,0x82,0x59,0x3a,0xa3,0xbd,0x92,0xd6,0x47,0xd2,0x11,0x44,0x1b,0x6c,0xa4,0x38,0xbf,0xb3,0x46,0xa6,0xff,0xf0,0xbe,0x29,0xcf,0x2b,0xbc,0xee,0x6d,0x8d,0xb2,0x9c,0x2f,0xbc,0x7e,0x02,0xc3,0x50,0x8e,0xae,0x67,0x75,0x28,0xdc,0x3b,0x8e,0x71,0x60,0xdf,0xd1,0xd2,0x8e,0x73,0x61,0x14,0x22,0x17,0x8a,0x45,0x78,0xab,0x2a,0xf7,0xa4,0x4f,0x87,0x3c,0x96,0x01,0x39,0x01,0x37,0xee,0x89,0x13,0x3e,0x41,0xa8,0xb4,0xc2,0xe1,0x68,0x5a,0x75,0x1d,0x06,0x9e,0x13,0x2e,0xa9,0xa0,0xb9,0xcd,0x59,0x45,0x72,0x56,0xd2,0xea,0x7a,0x1a,0x94,0x8e,0x59,0x81,0x36,0x32,0x5e,0x66,0xd3,0xc9,0xf0,0x26,0x80,0x72,0x95,0xcd,0x27,0x0d,0x3b,0x31,0xcb,0xc3,0xc1,0xf2,0x6f,0xfd,0x83,0xb0,0x31,0x0a,0x29,0x3a,0xa7,0x8c,0x36,0xdc,0x4b,0x40,0x06,0x80,0xf8,0xfa,0x11,0x31,0x84,0x96,0xb5,0x99,0x61,0x3e,0x59,0x6e,0xe1,0x19,0xff,0x05,0xaa,0x8a,0xa1,0xa5,0x17,0xed,0x47,0xaa,0xd5,0xce,0xeb,0xf7,0x1e,0xf3,0x8f,0xa0,0x49,0x16,0x31,0x4e,0x88,0xb8,0xde,0xf9,0x46,0x09,0x7b,0x7e,0x25,0x02,0x1f,0x21,0xeb,0x85,0xd1,0x65,0xd9,0xde,0x3b,0xe9,0x92,0xe8,0x06,0x1c,0xcd,0x13,0xaf,0xde,0xb2,0xb1,0x44,0x4e,0x6b,0x5d,0xe8,0x28,0xc2,0x7e,0x99,0xb2,0x66,0x24,0x14,0x33,0xa4,0x47,0xc1,0x99,0x02,0x91,0x44,0xfd,0x52,0x0e,0x2d,0x2c,0x3c,0x44,0x2b,0xe3,0x09,0xb1,0xd8,0x6d,0x38,0x27,0x0d,0xcf,0x3c,0xc3,0xbc,0xdd,0x4a,0x26,0x5d,0x76,0xe4,0xe6,0x00,0x60,0x95,0xbb,0xa5,0xbb,0x34,0x7f,0x4c,0x61,0xd9,0xc5,0xed,0x2f,0x79,0x61,0x91,0x4b,0x24,0x09,0xc8,0x3b,0xc0,0xba,0xcd,0xee,0x7b,0x66,0xa8,0x91,0x2a,0x2e,0x21,0x3a,0xb0,0xb9,0xec,0xd2,0x54,0x4e,0x5c,0x7d,0xb8,0x40,0xe4,0xf8,0x7c,0x97,0xb0,0xf6,0xf2,0xf1,0x46,0x4f,0xe5,0x4d,0xa5,0x8d,0x8f,0x80,0xc8,0x33,0x28,0x21,0x2c,0xb0,0xd0,0x9a,0xf1,0x7a,0x60,0x74,0x95,0x78,0x18,0xe7,0x2b,0x47,0xe1,0xa5,0x8e,0x17,0x24,0xd9,0x8e,0x0b,0x06,0xf6,0x0d,0xd5,0x63,0xfe,0xca,0x23,0x76,0x5c,0x20,0x76,0x5e,0xea,0x07,0x1b,0x94,0x9d,0xad,0xae,0x38,0x22,0x4f,0xdc,0xdc,0xc5,0xdb,0xe8,0x83,0x72,0x28,0xaa,0x27,0x6b,0x39,0x5e,0xc0,0x8a,0xdc,0x71,0x5b,0x54,0x55,0x99,0x3d,0xab,0x9c,0x03,0xa5,0xae,0xcc,0x25,0x58,0x45,0x7d,0xcf,0xfc,0xe6,0x15,0xc9,0xa3,0xba,0xb1,0xe6,0x41,0x3e,0x49,0x43,0xed,0xe2,0xed,0x3c,0x89,0x86,0xb1,0x99,0x35,0x2a,0x55,0x6a,0xd1,0xce,0xf9,0xcf,0x7d,0x72,0x9e,0x90,0x2e,0x12,0x3f,0x67,0xc1,0xb5,0xd1,0xea,0x77,0x5f,0x40,0x8f,0x0b,0x13,0x1c,0x21,0x9f,0xb3,0xc0,0xd7,0x12,0x4e,0x95,0x76,0xf6,0xe9,0x00,0x1c,0x9d,0x96,0x87,0xc2,0x3a,0x2f,0x4c,0xf2,0xaa,0x5f,0xb6,0x8b,0x8e,0x64,0xaa,0x2b,0x24,0x2e,0x13,0xd2,0xe4,0x96,0x76,0xf1,0x72,0x6a,0xac,0x9b,0xe0,0x0f,0x2f,0x31,0xbc,0x98,0x4c,0xea,0x49,0x45,0xf0,0x96,0x29,0xe9,0x96,0xa0,0xa3,0xa2,0xac,0xcf,0x5b,0x46,0x0b,0x77,0xfb,0xe7,0x09,0x16,0x80,0x8f,0xb0,0xbb,0x24,0x1a,0x54,0x5e,0xc8,0xe7,0xe8,0x02,0x6c,0x40,0x94,0xa6,0x34,0x2d,0x96,0x48,0xcb,0x06,0xd9,0xf2,0x68,0x4e,0x7d,0x81,0x0e,0xc0,0x24,0x1c,0x97,0xaa,0x9d,0xdb,0x14,0x4e,0x69,0x7a,0x76,0x24,0x09,0xd0,0x9d,0x96,0xb3,0xcd,0x73,0x38,0x50,0x66,0xca,0x40,0x22,0x91,0x9d,0x82,0x9d,0xba,0xb4,0x32,0x41,0x14,0xdf,0xf7,0x66,0xfd,0x76,0x6b,0x0b,0xf2,0xea,0xea,0x88,0xb9,0x77,0x82,0xc2,0x7a,0x60,0x58,0x33,0x8f,0x17,0xfd,0x11,0x2e,0xa8,0xb6,0xbd,0xc2,0x4a,0xf6,0x61,0x66,0xc8,0x4c,0x05,0x0f,0x9e,0x0e,0xa8,0xbf,0x43,0x33,0x5e,0x5b,0xc0,0xd5,0xfe,0xcd,0x87,0x7c,0x9a,0x45,0x23,0x1c,0x36,0xef,0xc9,0xe9,0xd5,0x07,0x6c,0x66,0x7a,0x93,0x03,0x30,0xd0,0x3a,0xa7,0xb3,0x13,0xdc,0x5c,0x5e,0x6d,0x91,0xc7,0xa1,0x17,0x26,0xad,0x9b,0xb7,0x0f,0x45,0x1c,0x5c,0x32,0x22,0xe0,0x19,0x16,0x86,0x12,0x97,0x3d,0x6a,0x2a,0x45,0x5c,0xc7,0xce,0xe9,0xfa,0x1e,0x66,0x8d,0x52,0x19,0x19,0xdf,0x13,0x49,0x3b,0xd7,0xee,0x4e,0xa5,0xb2,0xd2,0x8b,0x02,0x07,0x73,0xb4,0x5d,0x6c,0x43,0xe5,0x6a,0x65,0x88,0xe5,0x67,0x1f,0x1c,0xcd,0x90,0xa8,0xce,0x02,0x34,0x7a,0x09,0xa0,0xb8,0xb8,0x9e,0x82,0xfd,0x94,0xb3,0x6f,0x26,0x37,0x46,0x8e,0x88,0xb2,0x3d,0x04,0x6a,0x85,0x96,0x6e,0x4e,0x29,0xcb,0xbc,0xbe,0xd3,0x5d,0x39,0x87,0xc1,0x07,0x02,0xf6,0x0b,0x8b,0x16,0xaf,0xd7,0x65,0x0b,0x22,0x2f,0x72,0x01,0xe7,0x03,0x17,0x90,0x92,0xa0,0xa8,0x37,0x3d,0x75,0x25,0xdb,0xde,0x0c,0x02,0x6a,0x4c,0x2f,0xa7,0xc3,0x33,0x02,0x78,0x10,0x4d,0x71,0xb6,0xc4,0xb2,0xe3,0x55,0x9d,0xfc,0x21,0x23,0xb4,0xb9,0xc2,0x97,0x54,0x5d,0x6e,0x6e,0xf8,0xc5,0x0f,0x22,0x9e,0xef,0xb8,0xe9,0x70,0x3a,0x62,0x6b,0xe3,0xca,0xe9,0x12,0x8b,0x83,0xe8,0xb5,0x0c,0x22,0x53,0xee,0xd2,0xea,0xe5,0xfa,0xd7,0x6a,0x36,0x9a,0x0a,0x93,0xa8,0x45,0x80,0x22,0xe7,0x91,0x48,0x5b,0xc6,0x8a,0x0d,0xfe,0xe2,0x2f,0x8e,0x96,0xbd,0x95,0x45,0x42,0x3f,0x72,0xfd,0xd4,0x01,0x2e,0x4b,0xbb,0xc5,0x0d,0x38,0x21,0x4b,0xfb,0xde,0xc1,0xf0,0x0e,0x80,0x7b,0x45,0xae,0x31,0x23,0x71,0x4c,0xdd,0xfc,0x90,0xf0,0x7c,0x59,0x84,0x96,0x4f,0x4a,0x25,0x3a,0xb4,0x9b,0x0a,0xdd,0x44,0x56,0xda,0x81,0xfc,0x33,0x19,0x3c,0xe1,0x99,0xb6,0xda,0x6d,0xc4,0x58,0x6e,0x3e,0xe3,0xcf,0x12,0x88,0x92,0x1a,0xb5,0x63,0x22,0x50,0x69,0xd0,0xc4,0x52,0xfd,0x59,0x72,0x89,0xa1,0x1d,0x92,0x33,0xd6,0xdd,0xfb,0xa3,0x69,0x43,0xf4,0x1c,0x8f,0x0c,0xbb,0x17,0x2a,0xa7,0xc3,0xc0,0xc6,0x12,0x43,0x65,0x55,0xcf,0xee,0x85,0x1c,0x98,0x9d,0x07,0xc2,0x3c,0x14,0x53,0x67,0x43,0xdb,0xe6,0x00,0x24,0x7c,0x8e,0xbf,0xa4,0x20,0x3d,0x08,0xc9,0xc6,0xfd,0xf0,0x73,0x0e,0x84,0x0a,0x00,0x8f,0x2b,0x3e,0xb0,0x26,0x87,0x7b,0x29,0x4e,0x71,0x86,0x8e,0xfa,0x86,0x2a,0x27,0x97,0xf8,0x4e,0x5c,0x00,0xdd,0x70,0xc1,0xe6,0x12,0x3d,0xc7,0x8a,0xb6,0x91,0xc3,0x2f,0x29,0x5b,0xd8,0xd5,0xec,0x06,0x3f,0x5a,0x90,0xb3,0x64,0x5f,0x34,0x5a,0x81,0xbb,0xd9,0xfe,0x2e,0x67,0x7d,0x82,0x4b,0x03,0x21,0x22,0xf8,0x01,0xc6,0xda,0x73,0x4e,0x76,0x7f,0xb2,0xf3,0x0c,0x2d,0x14,0x95,0x99,0xd9,0x41,0x2e,0x55,0x56,0xf3,0xde,0x51,0x09,0x9b,0xa8,0x8a,0xb1,0x3f,0x36,0xae,0x5f,0xc3,0xde,0xda,0xf0,0x67,0x60,0x5d,0x9d,0x0d,0x0e,0x19,0x43,0xdd,0xb2,0xc3,0x4e,0x02,0x73,0xc8,0x51,0x0d,0xce,0x1b,0x26,0x8c,0x02,0xbe,0x22,0x49,0x46,0x6f,0x45,0xb0,0x74,0xde,0xdd,0xed,0x8c,0xa2,0xa9,0x40,0xb2,0x47,0xff,0xcf,0xd4,0xf4,0x02,0x92,0x98,0x94,0xe8,0xa3,0x0f,0x3b,0x1b,0xc4,0xc2,0xfd,0xf2,0x30,0x9f,0x85,0x16,0x14,0x00,0x2d,0x1e,0xb4,0xac,0xc4,0xae,0x34,0x53,0xa9,0x07,0xf0,0xfe,0x35,0xa5,0x2c,0x8a,0xf3,0x49,0x43,0x3a,0x4b,0x62,0xec,0xe2,0xf1,0x12,0x7c,0x8f,0xa7,0x26,0x36,0x6c,0xc2,0x4b,0xd0,0xe4,0xd9,0x72,0x3d,0xf5,0x89,0xa8,0x1c,0x1e,0x31,0x7c,0x51,0xa2,0x7e,0xa7,0x61,0x99,0x6d,0x8e,0x49,0x10,0xc4,0x77,0x7d,0xb2,0xc1,0xa6,0x16,0xe5,0x7d,0x68,0x3b,0x96,0xf1,0x46,0x9c,0x92,0xac,0xc4,0xc3,0x33,0xd4,0x6a,0xe4,0xc8,0x8c,0x6e,0xda,0x39,0x9f,0xa1,0x2c,0x30,0x52,0xb5,0xa9,0x08,0x01,0xf5,0xe9,0x50,0x81,0x9e,0x15,0x0b,0x7b,0x3c,0xe7,0xfb,0xcd,0xe2,0x5c,0x1e,0xc3,0x85,0x00,0xee,0x1b,0x36,0xa0,0xaf,0xb9,0xce,0x40,0xdc,0x5e,0x06,0xee,0xe2,0x63,0x16,0x13,0x8d,0x99,0xef,0x37,0x2a,0x1b,0x58,0xcb,0xd2,0xe5,0x02,0x79,0x27,0x91,0xb3,0x6a,0x13,0x32,0x5a,0x8f,0xbb,0xd9,0x80,0x24,0x62,0x7d,0x92,0x45,0x06,0x40,0x33,0xbf,0xae,0xc5,0xcb,0x58,0xca,0x69,0x7e,0xe5,0xf3,0x2c,0x26,0x96,0xb8,0xb5,0x56,0x6a,0xbb,0x57,0x6c,0xf7,0x5f,0xff,0x1e,0x9b,0xc0,0x99,0x95,0x2e,0x23,0x55,0x56,0xe0,0xc2,0xf0,0xe9,0xdc,0x6e,0x8d,0xd4,0x1e,0x09,0x2f,0xea,0xbc,0xa7,0xd9,0xb0,0x66,0x1a,0x7d,0x8a,0x00,0xb3,0x87,0x2e,0xff,0xec,0xbd,0xd2,0x4c,0x08,0xff,0x76,0xef,0xe2,0x93,0x1a,0x84,0x9e,0x51,0x39,0x31,0x31,0xd3,0x62,0xcf,0xcc,0xd2,0x04,0x93,0x69,0xc9,0xa2,0x37,0x07,0x0e,0x4c,0xd0,0xdc,0xdd,0xf5,0x1c,0x64,0x86,0xbf,0xb8,0x52,0xa1,0x42,0xd7,0xad,0xe8,0xdc,0x5d,0xd3,0x6d,0xd2,0xf4,0x75,0x16,0x26,0xa8,0x25,0xb4,0x3e,0x45,0xbb,0x55,0x6e,0xe0,0xe4,0xf2,0x12,0x84,0x01,0xb0,0xb6,0x38,0x46,0xad,0x21,0x49,0x78,0xe9,0xfe,0x3d,0x76,0x9e,0xe5,0xb7,0x17,0x22,0x01,0x76,0xba,0xb0,0xe7,0x64,0x56,0x7b,0x8a,0x47,0x5c,0x1c,0x22,0xfc,0xa3,0xc1,0xc3,0x01,0x45,0x62,0x6a,0xa6,0xeb,0x09,0x0e,0xcb,0x97,0xad,0xc3,0xaa,0x35,0x44,0x32,0x76,0xd9,0xf5,0xe9,0x87,0x01,0x9d,0xf8,0x28,0x22,0x3d,0x1d,0xcc,0x9d,0xe2,0xe1,0x78,0xb4,0x8b,0x95,0xb7,0x0d,0x37,0x31,0x80,0xb2,0xd8,0xed,0x10,0x56,0x01,0x8e,0xf7,0xf9,0x15,0x90,0xa0,0xb8,0xee,0xce,0x44,0x42,0x4e,0x2a,0x91,0xe3,0x01,0x1a,0x90,0x99,0xfc,0x2e,0x35,0x2e,0x45,0x5e,0x8b,0x88,0xed,0x02,0x7c,0x69,0x9d,0xa6,0x37,0x41,0x31,0x48,0xdb,0xb0,0xd1,0xec,0x6e,0x93,0x7e,0x98,0x11,0x87,0x23,0x3a,0x8e,0x29,0xc2,0xd4,0x73,0xcd,0x62,0x66,0xdf,0xf0,0x06,0x2d,0xf4,0x43,0xbb,0x36,0x40,0x38,0x5d,0x7e,0xe4,0xde,0xf1,0x26,0x09,0x80,0x95,0xae,0x23,0xc2,0x41,0xbf,0x08,0xc3,0xe5,0x39,0x73,0xae,0x8d,0x94,0x08,0x5a,0x5b,0xc1,0x57,0xa9,0x52,0xc3,0x2b,0x42,0x45,0x88,0xf6,0xfb,0xc4,0x0c,0x6e,0xdd,0x3c,0xd0,0x5c,0x0e,0x65,0x66,0xd1,0xdb,0x01,0x0e,0xbf,0xbf,0xab,0xb3,0x20,0x40,0x4b,0x61,0xdf,0xc2,0xf1,0x74,0x96,0x4a,0xa4,0xa8,0x29,0x0a,0x51,0x79,0xcc,0xe3,0xcd,0x72,0x67,0x6e,0xd1,0x94,0x05,0x22,0xa4,0x38,0x82,0xa0,0x39,0xe5,0x48,0xd6,0x7d,0xaa,0xfe,0xa3,0x96,0x37,0xb4,0xc8,0xbd,0xde,0x5c,0x72,0xd0,0x78,0xf4,0x84,0x7e,0x15,0xac,0xde,0x55,0xa7,0x78,0xad,0x4f,0x43,0xf4,0xae,0x60,0xe8,0x5c,0x08,0x89,0xa8,0x34,0x7a,0x5e,0x9b,0x48,0xd8,0xb0,0xd2,0x74,0xff,0xf2,0x95,0x20,0x76,0x94,0x24,0x80,0x28,0x44,0xda,0x60,0xca,0xa9,0x9b,0x87,0xdf,0xc5,0xd3,0x6d,0x7d,0xab,0xe7,0x73,0x96,0xe9,0xaf,0xc3,0xdd,0xb9,0x0a,0xa4,0xef,0xb3,0xca,0x28,0xa2,0x29,0x68,0xcc,0xc4,0xf8,0x78,0x7e,0x49,0x42,0x9e,0xd4,0x1a,0x13,0xa4,0x98,0xd7,0x7e,0xe2,0x5c,0x42,0xff,0x8c,0x19,0x7a,0x1f,0x28,0xb8,0x9e,0xbb,0x45,0x4c,0x22,0x49,0x48,0xed,0x68,0xdf,0xe5,0x8c,0x8a,0x84,0x39,0x33,0xaa,0x49,0xaa,0xda,0xe8,0xeb,0x0d,0x64,0x32,0x97,0xa9,0x38,0x8e,0x61,0x41,0x14,0xbe,0x8d,0xfb,0x4d,0xc3,0x90,0x94,0x1f,0x0f,0x59,0x37,0xa8,0xa3,0x8f,0xde,0x44,0x12,0x7b,0x7e,0xe7,0xa0,0xbb,0x20,0x8c,0x85,0xeb,0xb8,0x41,0x1c,0xd4,0x68,0x8b,0xd9,0xb8,0x0e,0x8a,0x85,0xf0,0x7b,0x2a,0x06,0x43,0x53,0xc8,0xca,0xe4,0x4b,0x71,0x2a,0x03,0x3b,0x44,0x40,0x39,0x46,0x9a,0xbe,0xd1,0xec,0x67,0x4b,0x76,0x8e,0x04,0xba,0x1a,0x2e,0xac,0xff,0xa9,0xd6,0x63,0x1c,0x61,0x46,0xf2,0xe1,0x1a,0x15,0x7c,0x8d,0xb9,0x3d,0xa6,0x8f,0x4d,0xa6,0xc5,0xa9,0x75,0x97,0xe9,0x7a,0x9a,0x9c,0x2d,0x1c,0x36,0x26,0xc8,0xcb,0xd7,0x92,0x6c,0x64,0xb6,0x90,0x12,0xe8,0x25,0x5e,0xb0,0xa4,0x5d,0x9e,0x50,0x15,0x41,0x8b,0xf3,0x38,0x11,0x20,0xb4,0xc4,0x7b,0xca,0x6e,0x60,0x59,0x7b,0xe0,0xea,0x58,0x1c,0x97,0x85,0x6b,0xb2,0x3f,0xe4,0x45,0x4b,0xcb,0xcd,0x76,0xf6,0x78,0x39,0x8e,0xa2,0x1e,0x17,0xaf,0x42,0xef,0xe5,0xd5,0x6b,0x67,0x45,0x6a,0x84,0x89,0x01,0x1b,0xb9,0xac,0x57,0xc3,0xd0,0x43,0xcb,0x67,0x72,0xc0,0xec,0x0c,0x14,0x85,0x90,0xa4,0xd6,0x21,0xb7,0x57,0x6c,0xd9,0xd9,0xf7,0xf9,0x80,0x5e,0x9d,0xb0,0x3b,0x24,0x7d,0x5d,0x28,0x2a,0x57,0x5e,0x78,0x79,0x86,0x0b,0x15,0x1d,0x48,0x7b,0xba,0xa1,0xac,0xb2,0x5c,0x06,0x7a,0x86,0x0a,0xfa,0x11,0xa3,0xa4,0xbe,0xbd,0xae,0x4d,0x42,0x5d,0x65,0xec,0xe4,0xef,0x19,0x80,0xe8,0xa0,0xba,0x21,0x4d,0x76,0x5b,0xd8,0xb5,0xf9,0x28,0x78,0x13,0x5a,0xae,0x26,0x0a,0x3f,0x5e,0x8c,0xe1,0xcd,0xed,0x48,0x72,0x33,0x72,0x33,0x62,0x21,0xf2,0xb0,0xb5,0xd0,0x1b,0x50,0x52,0x76,0x7c,0x9c,0xfe,0x19,0x3d,0x9c,0x52,0xb9,0xdb,0x4b,0x3e,0x5f,0x65,0x9d,0xdb,0xbc,0x0e,0x98,0x82,0x8e,0x48,0x1b,0x32,0x5e,0x54,0x18,0xca,0xe0,0xf5,0xa8,0x67,0xcd,0x8d,0x1a,0x58,0x3d,0x42,0x6a,0xb7,0xc2,0x80,0x49,0x5d,0x75,0x86,0x04,0xed,0x7e,0x54,0xa3,0xa2,0xb1,0xd2,0x5f,0x2e,0xc8,0x73,0xe3,0xae,0x65,0x0b,0x90,0x82,0xa9,0xa9,0x1c,0x3e,0x4d,0x71,0xf9,0x29,0xe2,0x15,0xc1,0x3e,0x9b,0xae,0x28,0x1e,0x6a,0x27,0xc8,0xc2,0xdd,0xb8,0xa8,0x64,0x96,0xfc,0x97,0x1e,0x21,0xdb,0xb1,0xbd,0xd9,0x3b,0x5d,0x41,0x73,0x9e,0xf6,0xe0,0x07,0x3e,0xaa,0x9b,0x47,0xc1,0x44,0x2e,0x53,0x6d,0x1e,0xe9,0x69,0x34,0x12,0x41,0x18,0xdc,0xb1,0x3a,0x66,0x42,0x9f,0xcd,0xe6,0x03,0x7f,0x73,0x0d,0xa2,0x02,0x5d,0x29,0x44,0xe3,0xed,0xe3,0x1d,0x77,0x5e,0x9e,0x86,0x09,0xef,0x1e,0x42,0xaa,0xbe,0xe6,0x55,0x57,0x4e,0x17,0xab,0xf1,0x6e,0x0b,0x2d,0xe7,0xa4,0x64,0x2e,0x0e,0xde,0x70,0x60,0x12,0xcf,0xf7,0x0f,0x88,0x4c,0x1a,0xa9,0x24,0x1c,0x35,0x46,0xdc,0xf6,0xe1,0xcc,0xd5,0x20,0x99,0xf0,0x9c,0xe1,0x88,0xb4,0x85,0xca,0x6c,0xb0,0x5e,0x03,0xf6,0x9f,0x36,0xa3,0x1d,0x34,0xbf,0xf3,0x41,0xdf,0x2a,0x62,0x05,0xf5,0xcd,0xca,0x73,0x0f,0x80,0x7a,0xac,0x9a,0x44,0x57,0x27,0x79,0x41,0x55,0x8e,0xcf,0x64,0x96,0x9c,0x6c,0xcd,0x1e,0x3f,0x6a,0x9c,0xbe,0xdb,0xcb,0xc4,0xf1,0x52,0x0b,0x09,0x04,0x09,0x36,0xb1,0x83,0xc3,0x2a,0x48,0x51,0x2c,0x07,0xf0,0xe6,0x25,0x56,0x5e,0xf2,0xba,0x5c,0x40,0x3a,0x75,0xc6,0x6f,0xc5,0xfb,0x5b,0x01,0x94,0xbd,0xc2,0xab,0x03,0x19,0x35,0x7e,0xd0,0xb7,0xd8,0x7c,0x44,0xd0,0xe7,0x14,0x0c,0x05,0x36,0x26,0x96,0x70,0xaf,0x40,0x5a,0x71,0xd6,0x04,0x0a,0x08,0x25,0x9b,0x89,0x63,0x55,0xc3,0x7d,0x78,0x9b,0x85,0x9c,0x09,0x1a,0x94,0x96,0x15,0xbe,0x3c,0x24,0xc3,0x39,0x7f,0xd7,0xa4,0x85,0x87,0x76,0xb3,0x49,0x26,0xb5,0xfa,0xea,0xc6,0x32,0xdc,0xf0,0x69,0x6a,0xa7,0x15,0x17,0x06,0x53,0xbb,0xb6,0xbe,0xf9,0x53,0xff,0x73,0x09,0x71,0xe8,0xd6,0x19,0x32,0xe9,0x9c,0x95,0xda,0x74,0x5f,0x5f,0x4e,0x6d,0xee,0xd9,0x12,0xee,0x96,0x91,0xb6,0x32,0x3f,0xc1,0x51,0xc1,0xce,0xf1,0xfe,0xfa,0x66,0xbf,0x31,0x40,0x81,0x71,0x42,0xca,0xa2,0xd5,0xea,0x2c,0x5e,0x8a,0x80,0x81,0x14,0x0d,0x02,0xd9,0x1b,0xc8,0x7a,0x5e,0x69,0x75,0x32,0x7b,0xcb,0x1d,0x5c,0xf3,0x8a,0x60,0xbe,0x8c,0x01,0x50,0x33,0x32,0x6d,0x3e,0xd3,0x85,0xd6,0x92,0xaa,0xe5,0x25,0x2e,0x05,0xd8,0xc2,0x81,0xf0,0x70,0x63,0x85,0x9e,0x7f,0xc5,0x2a,0x2e,0xd4,0xb7,0xcd,0xf7,0x31,0x51,0x75,0x96,0x6e,0xff,0x15,0x3f,0xcb,0x8f,0xbd,0xce,0x64,0x56,0x7b,0x76,0x9d,0x08,0x02,0x13,0x99,0x8a,0xe3,0x85,0x74,0x2a,0x3b,0x50,0xd8,0xf7,0xc5,0x42,0x52,0x62,0x92,0xaf,0x20,0x5f,0x73,0x8a,0xc0,0xcd,0xe7,0xea,0x7d,0x25,0x0d,0x96,0x18,0x72,0xa9,0x33,0xb2,0xcb,0xc1,0xcc,0x21,0x0d,0x69,0x5b,0xb8,0xb2,0x5c,0x26,0x9f,0x9f,0xb1,0x82,0x70,0xfa,0x51,0x1c,0x96,0xda,0xc6,0x0f,0xef,0x82,0xcc,0xb1,0x24,0x29,0x2c,0x55,0xd9,0xc5,0xa3,0xf3,0x40,0x60,0xd4,0x90,0x17,0x94,0x24,0x5a,0xb3,0x1e,0xd1,0x96,0x7f,0x5b,0xd8,0x9f,0x0c,0xe1,0x7e,0xff,0xab,0xae,0xab,0xb4,0x88,0x51,0x61,0x00,0xe3,0xb9,0x1f,0xa8,0x41,0x2a,0xe8,0x8d,0x38,0x66,0x45,0xe1,0x4c,0xce,0xb0,0x1a,0x80,0xd8,0x10,0xa6,0x20,0x04,0x36,0x4c,0x44,0xca,0x5c,0xf0,0x29,0x69,0xc1,0x15,0x84,0x28,0x64,0x32,0xb4,0x8f,0xc1,0xca,0xa8,0x45,0x91,0x88,0xef,0x7f,0x07,0x2e,0x84,0x90,0xac,0xc6,0x6a,0xb7,0x4f,0x7e,0xd0,0xe8,0xe4,0x06,0xce,0x61,0x1c,0x83,0xda,0xad,0xd1,0x5d,0xe8,0xea,0xe9,0x0c,0x7b,0x7e,0x93,0xae,0x32,0x9b,0x11,0x56,0xf8,0xb4,0xf6,0xfe,0x26,0x6e,0xd9,0x2d,0x52,0x89,0x83,0x16,0xac,0x97,0x4e,0x16,0x15,0x1a,0x65,0x39,0xe4,0x25,0x50,0x5f,0x66,0x95,0x9f,0xd0,0x2e,0x86,0x4d,0x66,0x2f,0xda,0xd3,0x6b,0x8d,0x7e,0xb1,0xc8,0x01,0x47,0x71,0x2c,0x83,0x9f,0xe5,0xf7,0x34,0xd2,0x4c,0x25,0x18,0xa6,0x29,0xfe,0x2d,0x86,0xc9,0xf8,0x75,0xac,0x59,0x7e,0x87,0xeb,0x15,0x3e,0xd5,0x9a,0xd3,0x4d,0xfc,0x30,0x1c,0xf5,0xfd,0x62,0x01,0x34,0x07,0xb3,0x0d,0xba,0xb4,0xb9,0x70,0x4a,0x9a,0xc7,0x5d,0xc1,0xaf,0xde,0x91,0xae,0x04,0x1a,0xc7,0x4d,0xdc,0x82,0xd1,0xca,0xf1,0x5c,0x71,0xbc,0x14,0x3a,0x31,0x0e,0x29,0x94,0xd1,0x98,0x62,0x38,0x8a,0x43,0x73,0x6c,0x29,0x22,0x9c,0x3e,0xb1,0xc6,0x48,0x3a,0x64,0x7a,0x39,0x58,0xf1,0x0e,0xb9,0x19,0x61,0x22,0x24,0x26,0x45,0xe6,0xd0,0xeb,0xe5,0xfa,0x3c,0x6e,0x88,0x92,0x18,0x32,0x29,0xcf,0xa3,0xbe,0xd7,0xef,0x77,0x5e,0x7d,0x8a,0x06,0x67,0x17,0x61,0xad,0xa2,0xcd,0xd2,0xf9,0x40,0x56,0x79,0x10,0xeb,0x04,0x1b,0x31,0x8b,0xfb,0xbc,0x3d,0x6e,0x43,0x41,0x8e,0xdf,0xc1,0x98,0x5b,0xc9,0x3b,0xa9,0x34,0x42,0xfb,0x44,0xc9,0x60,0xd0,0xf1,0x21,0x69,0x81,0xc6,0x11,0x4e,0x20,0x4b,0xc5,0x98,0x4e,0xc8,0x58,0x0e,0x6c,0xa0,0xfe,0xf3,0x1d,0x29,0x35,0xc2,0x73,0x8c,0xb1,0x66,0x89,0xb9,0xc7,0xe2,0xfd,0x1b,0x8a,0xad,0xa5,0xb3,0x9e,0x38,0x44,0x9c,0xd7,0xd9,0x68,0x30,0x78,0x66,0xe4,0xdc,0x1c,0x26,0xb2,0x4f,0x81,0xec,0xc6,0xe5,0x5a,0x5e,0x76,0x91,0x8c,0x3c,0x1d,0x3a,0xbf,0xa7,0x33,0xdf,0x44,0x5f,0x41,0x67,0xf7,0x07,0x0d,0x27,0x9d,0x92,0xa4,0x6d,0x34,0x76,0x71,0x26,0xe4,0xad,0xa0,0x0e,0x91,0x06,0x06,0xa7,0x38,0x5b,0x38,0x52,0xdc,0xbc,0xe4,0xf6,0x2f,0x11,0x85,0x9a,0x14,0x9e,0xc2,0x2c,0xac,0xad,0xd9,0x92,0x5d,0x46,0x53,0x6a,0x00,0xf3,0x1c,0x39,0xa9,0xf3,0xab,0xc6,0x30,0x43,0x4e,0x6f,0x69,0xf4,0x12,0x18,0x4d,0x92,0xa5,0x21,0x34,0xaf,0xc8,0x5c,0xdc,0xc8,0xda,0x3e,0x19,0x58,0x5a,0xa6,0xdf,0x16,0x31,0x46,0xed,0x3d,0xde,0xe6,0x4c,0x66,0x77,0x9e,0x32,0x85,0x30,0x11,0x97,0x29,0xd6,0xf6,0x73,0xcd,0x7c,0x4f,0xdf,0xf7,0x50,0xbd,0x21,0xab,0xb6,0xcf,0x93,0x32,0x41,0x6a,0xec,0x17,0x15,0x10,0x3e,0xcc,0xa2,0x0f,0x75,0x27,0x9c,0x51,0xc3,0xa1,0x8f,0xf1,0x62,0x05,0xb7,0x91,0x28,0x12,0x29,0x3e,0x4e,0xb6,0xc1,0x9b,0x65,0x5a,0x6d,0xf4,0xdb,0xfb,0x3c,0x2a,0x90,0x5b,0xb4,0xc7,0x70,0xbf,0x68,0x66,0x8f,0xef,0x05,0x0a,0x14,0x8b,0xa9,0xbe,0xf9,0x33,0x68,0x66,0x5e,0xee,0xf7,0x16,0x03,0x7f,0x95,0xaa,0xb3,0x1f,0x19,0x4a,0x4d,0x87,0xdd,0x57,0x17,0x72,0x2f,0xd1,0xf1,0x70,0xa1,0x05,0xb0,0xec,0xbc,0xc0,0x53,0x4a,0x6b,0xb0,0x7c,0x90,0x51,0xb3,0xaf,0xa9,0x33,0xca,0x44,0x1e,0x48,0x7e,0x6f,0xe7,0xfd,0x02,0x04,0x83,0xa1,0xa6,0xb9,0x2f,0x45,0x5a,0x82,0xc8,0xcf,0xfa,0xf2,0x48,0x8d,0x99,0xe0,0x29,0xa3,0x96,0xd6,0xb5,0xed,0xf9,0x6e,0x51,0x40,0x81,0x61,0x0d,0x20,0x22,0xb4,0xa9,0x85,0xdc,0x52,0x45,0x3d,0x6d,0xf1,0xe1,0xf9,0x14,0x8d,0x9d,0xe0,0xd2,0x70,0x29,0x50,0x9f,0xf8,0xce,0xf5,0x2e,0x8e,0x6d,0x12,0xb9,0x3b,0x31,0x57,0x22,0xd9,0xc2,0xed,0xf6,0x63,0xe6,0x42,0x88,0x14,0x02,0x29,0x6d,0x35,0xb2,0xcd,0xe2,0x73,0x5a,0x71,0x95,0x8e,0xd7,0x02,0x2a,0xa8,0x9e,0xea,0x41,0x48,0x42,0x5d,0x44,0xe0,0xe6,0x1e,0x86,0xab,0x89,0xb1,0xba,0xe3,0x2b,0x49,0x01,0xdd,0x96,0xc0,0xbd,0xfc,0x95,0x32,0xa2,0x25,0x56,0x2d,0x49,0x98,0xaa,0xd9,0xf2,0x65,0x22,0xfc,0x90,0x00,0x20,0xa1,0x3f,0x92,0xac,0xca,0x5a,0x5d,0x0a,0x98,0x58,0xcc,0x80,0x66,0x3c,0x9c,0x36,0xb8,0xc6,0x1f,0x24,0x55,0x36,0xee,0xda,0xd1,0x0e,0xab,0x92,0xb5,0xce,0x26,0x16,0xcf,0x47,0x9c,0xca,0xef,0xbe,0xf5,0x64,0xab,0xb9,0xb0,0x1b,0xdf,0x4f,0x39,0xba,0xdd,0xd8,0xe1,0x54,0x45,0xdb,0x89,0x6e,0x79,0x9a,0xba,0x4f,0x96,0xae,0xcf,0x53,0x50,0x31,0xf8,0xfe,0x11,0x58,0x60,0x9f,0x31,0xf1,0xe0,0x3b,0x4d,0x1e,0xdc,0xf6,0xe0,0x18,0x04,0x62,0x91,0xce,0x24,0x1e,0x81,0x47,0x38,0xe3,0x0b,0x9a,0xf1,0x0f,0xda,0x2d,0x9b,0xdb,0x25,0x28,0x8b,0x9f,0xcd,0xc0,0x10,0x69,0xe6,0x99,0xe4,0xaa,0x17,0x01,0xf6,0xdf,0x30,0xec,0x1b,0x71,0xda,0x69,0xc8,0x82,0x78,0x3a,0xe0,0xe5,0x63,0xd2,0xd3,0x13,0x43,0x77,0xbd,0x81,0x6e,0xcf,0x2a,0x23,0x31,0xa2,0xde,0x09,0x64,0xaa,0x18,0x3f,0xd9,0xf6,0x2a,0x5e,0x7b,0xaf,0xaa,0xff,0x13,0xc2,0xaf,0xba,0x87,0x53,0x5c,0x56,0x3f,0xeb,0x3b,0x8c,0x42,0x8d,0xb7,0x8e,0xcb,0xb0,0xf4,0x22,0xed,0x65,0xe4,0xb8,0x87,0xd8,0xc5,0xaa,0x1e,0xbf,0x00,0x22,0x3d,0x6a,0xcc,0x06,0x62,0xf1,0x6c,0x3c,0x02,0xa3,0x96,0x85,0xae,0x2f,0xa4,0xe8,0xd5,0xe2,0xdc,0xd1,0x4a,0x01,0x7b,0x7d,0x2c,0x4c,0xc9,0x52,0xb9,0x3a,0x09,0x54,0x6a,0x6e,0x8a,0x71,0x38,0x36,0xf0,0x0f,0xa9,0x9e,0x4e,0x28,0x46,0x76,0xb4,0xd8,0xa4,0xa0,0x11,0x54,0xbd,0x54,0x9a,0x83,0x0b,0x62,0xb0,0x3b,0xd5,0xc2,0xe6,0x62,0x49,0x26,0x8d,0x08,0x13,0x1f,0x95,0xa2,0xef,0x8d,0xe0,0xbe,0x1d,0x5e,0xe4,0x69,0x4e,0x3e,0xfa,0x11,0x98,0x9c,0x0f,0x38,0x68,0xc4,0xbd,0xdc,0xc4,0xbc,0xeb,0x84,0xd4,0x09,0x41,0xaf,0x6b,0x00,0x4a,0x02,0xdf,0x6d,0xca,0xf5,0x5b,0xb3,0x48,0x32,0x2d,0x82,0xa2,0xfd,0xf1,0x86,0xe3,0x5d,0x51,0xe0,0x87,0xf9,0x31,0x5a,0xb4,0xa2,0x79,0xd6,0x54,0x79,0xeb,0xff,0x55,0xcf,0x39,0xba,0x76,0xc8,0x1e,0x67,0x3d,0x32,0xc5,0x7a,0xd8,0x46,0xe9,0x03,0x65,0x7f,0x9f,0x85,0x31,0x31,0x99,0x4e,0xc2,0xd7,0xda,0xf1,0x6a,0x73,0x87,0x6c,0x04,0x89,0xa6,0x3d,0x88,0x8d,0xd9,0x41,0x3f,0xc2,0x06,0x80,0xda,0xfc,0x11,0xc9,0xb7,0x89,0xa5,0x50,0x4b,0x2d,0x5d,0x0e,0xee,0xf5,0xf8,0x16,0x8c,0x91,0xa0,0xc2,0x36,0x3d,0x47,0x1a,0xc4,0xd7,0xed,0xbe,0x68,0x70,0xcd,0xa2,0x0f,0x11,0x25,0x46,0xc0,0xb2,0xd5,0xee,0x35,0x58,0x6e,0x87,0x18,0x02,0x0a,0x34,0xc4,0xa6,0xc5,0x1b,0x4d,0x5d,0x6e,0x1d,0xed,0xea,0x65,0x1e,0x8b,0x93,0x1a,0xc0,0x2b,0x3a,0xa7,0x47,0xe4,0xe2,0xf5,0x1d,0x8d,0x42,0x99,0xaa,0x24,0x30,0x2a,0x5c,0x48,0xdb,0xf2,0xf5,0x7c,0x6a,0x8d,0x36,0x14,0x0a,0x99,0x3e,0xb8,0xa1,0xce,0xf7,0x5c,0x9c,0x6e,0x84,0xe0,0xfa,0x06,0x38,0xac,0x9e,0xaa,0xe9,0xc3,0x59,0x4e,0x75,0xa4,0xe6,0x1a,0x1b,0xb4,0x8b,0xb2,0xbd,0x42,0x0c,0x5a,0x59,0xa0,0xd2,0xfe,0x08,0x0f,0x75,0x82,0xaf,0x24,0x1a,0x3d,0x8a,0xc4,0xad,0xdf,0xb6,0x68,0x66,0xfa,0x91,0x1f,0x0c,0x1d,0x36,0xb2,0xf1,0xc9,0xdc,0x46,0x59,0x7a,0x7d,0xe4,0xf2,0x09,0x1a,0x9c,0x81,0xb4,0xca,0x41,0x2d,0x5d,0x2e,0xe5,0xc9,0xf5,0x0a,0x89,0x91,0x98,0xae,0x2c,0x35,0x57,0x36,0xd0,0xdd,0xea,0x79,0x6c,0x7d,0x87,0x9a,0x18,0x16,0x05,0x42,0xaf,0xbf,0x69,0xe6,0x73,0x5c,0x41,0x8a,0x13,0xf1,0xc9,0x2e,0xac,0xca,0xbd,0xc5,0x45,0x4e,0x60,0x61,0xfa,0x4a,0x05,0x1e,0xf4,0x86,0xad,0xa6,0x3a,0x36,0xf5,0x63,0x2f,0xdf,0x96,0x67,0xed,0x1f,0xd2,0xcf,0x50,0x4d,0x5c,0x3c,0xbe,0xab,0xbe,0x97,0x3c,0x0a,0xe0,0xef,0x75,0x78,0x56,0x68,0xc1,0xc0,0xd8,0xde,0xdc,0x07,0x1e,0xe7,0x8e,0xbf,0x7f,0x56,0xd5,0xbb,0xb5,0x98,0x08,0x51,0x3a,0x0f,0x84,0xc4,0xfd,0xe2,0xe4,0xf1,0xc0,0xdf,0x44,0x75,0x02,0x28,0xae,0xad,0x88,0x93,0x08,0x11,0xec,0xce,0x70,0x65,0x41,0x27,0xb7,0xd4,0x85,0xb8,0x37,0x0b,0x30,0xdd,0x78,0x6e,0x72,0x5c,0xde,0xc9,0xb5,0xb7,0x24,0x23,0x0b,0x1d,0x90,0x8c,0x6e,0x70,0xe1,0xfb,0xc8,0xae,0x58,0x5f,0x3f,0x01,0x82,0xae,0x9b,0x69,0xf1,0x0c,0xf8,0xc2,0x44,0x61,0x55,0x3b,0xa0,0xa2,0x93,0x93,0x1e,0x0b,0xe9,0xf6,0x7b,0x79,0x4c,0x5a,0xd0,0xc7,0xa0,0x83,0x32,0x39,0x18,0xe2,0x63,0x9b,0x7b,0x66,0xcb,0xfd,0xd2,0xbc,0x25,0x20,0x19,0x1d,0x9b,0x88,0x71,0x63,0xf2,0xe9,0xc9,0xdf,0x55,0x5c,0x00,0x3d,0xb7,0xbc,0x9f,0x67,0x10,0x13,0xf0,0xd5,0x45,0x69,0x50,0x3e,0xe5,0xbe,0x4d,0x87,0x18,0x03,0x14,0xe0,0x7f,0x41,0x44,0x42,0xf8,0xaa,0x34,0xd2,0x26,0x21,0x06,0x0a,0x94,0x9b,0x7e,0x56,0xb4,0xf0,0xde,0xb4,0x60,0x5d,0x30,0x04,0x81,0xac,0x98,0x7a,0xe7,0xf0,0xb4,0xbd,0x2c,0x74,0x32,0x22,0xb1,0xbe,0x80,0xf1,0x74,0x9e,0x82,0xfd,0x77,0x7c,0x59,0x30,0xd3,0xda,0xf8,0xb9,0x03,0x35,0x1e,0xfc,0x40,0x9b,0x6f,0x6b,0xc6,0xc3,0xdf,0xbe,0x29,0x0b,0x0e,0x03,0x83,0x33,0x05,0x0a,0xff,0x63,0xa9,0x8e,0x6b,0x57,0x39,0xd4,0xdc,0x82,0x82,0x41,0xe1,0x17,0xf0,0xa6,0x24,0x8c,0x4d,0x21,0xbb,0xb6,0xaf,0x9b,0x02,0x01,0xc2,0xa9,0x10,0x8f,0x68,0x55,0xd0,0xcb,0xaf,0xb7,0x36,0x36,0x55,0x82,0xb9,0xb3,0x7f,0x53,0xcd,0x97,0xb5,0x38,0x4e,0x6d,0x2e,0x07,0x9c,0x81,0x95,0x75,0xff,0xc5,0xc9,0xd7,0x42,0x4b,0x26,0x2e,0xb1,0xbc,0xaf,0x97,0x16,0x16,0xcb,0xcb,0x6e,0x65,0x9c,0x46,0xd3,0xf2,0x3e,0xea,0x60,0x56,0x79,0x7e,0x00,0x50,0x72,0x5d,0xd8,0xf6,0xa0,0xa4,0x24,0x19,0x0c,0x0e,0xa7,0x99,0x60,0x73,0xf5,0xfb,0xc3,0xa5,0x54,0x43,0x22,0x12,0x73,0xdb,0xf5,0xb2,0x84,0x4f,0xde,0xcb,0x5c,0x78,0x3d,0x52,0xc8,0xc7,0xe4,0x95,0x70,0x8a,0xe0,0xfe,0x57,0x7b,0x5b,0x4d,0xd7,0xc0,0xa0,0xa3,0x29,0x22,0x1e,0xd4,0x68,0xfb,0xe6,0x2b,0xc1,0xee,0xcb,0xa7,0x26,0x36,0x06,0x1e,0x83,0x85,0x6a,0x72,0xf2,0xed,0xf8,0x9a,0x1c,0x2f,0xbd,0x51,0xf8,0x9b,0x80,0x63,0x1b,0x13,0xe3,0xc4,0x58,0x7b,0x46,0x39,0xa1,0xca,0xe3,0xc1,0x47,0x16,0x18,0xea,0x78,0x73,0x53,0x53,0xc3,0x85,0xb0,0xb3,0x7b,0x23,0x26,0x7e,0x87,0xad,0x62,0x4c,0xb2,0xe6,0xdf,0xa1,0x67,0x3a,0x5a,0x4a,0x82,0xb8,0xd1,0x0e,0xcc,0xd4,0xf4,0xc1,0x45,0x10,0x40,0x56,0x47,0xca,0xe7,0xbf,0x75,0x6c,0x87,0x9f,0x98,0x50,0x48,0x2a,0xdd,0xc0,0xb8,0x89,0x12,0x6a,0x75,0x5b,0x47,0x9b,0x77,0x5a,0xcd,0xd0,0xf9,0xb7,0x2a,0x27,0x14,0x1a,0x84,0xae,0x07,0xdf,0xd6,0xeb,0xce,0xdf,0x56,0x51,0x22,0x0c,0xb2,0xb3,0x92,0x72,0xd9,0x78,0xa7,0xfe,0x5d,0x6e,0x75,0x4e,0x3a,0xce,0x9f,0x87,0x18,0x12,0xee,0xf8,0x22,0x41,0x40,0x43,0xf7,0xc1,0xad,0xbb,0x14,0x37,0x0b,0xf6,0xaf,0x9e,0x78,0x40,0xd4,0xc8,0xdc,0xad,0x2c,0x34,0x59,0x69,0x37,0xe2,0xfd,0x1d,0x8c,0x92,0x81,0xe0,0x32,0x09,0x78,0x7a,0x93,0xcc,0xca,0xc3,0x58,0x33,0x8f,0x22,0x21,0x7f,0x56,0x36,0xab,0xce,0xac,0x9a,0xd9,0x5f,0x79,0xa5,0x08,0xf7,0x1f,0x75,0xc9,0xd2,0x87,0xb9,0x33,0x3f,0x16,0x1f,0x90,0xba,0x6c,0x66,0xec,0xd0,0xc2,0xba,0xa1,0x37,0x00,0x27,0x84,0xbe,0x90,0x6e,0x0c,0x7e,0x58,0xeb,0x46,0x46,0x58,0x36,0x9b,0xa7,0x88,0x82,0x36,0x05,0xf7,0x30,0x15,0x0c,0xcf,0x3c,0x7e,0xf5,0xb8,0x8b,0x0c,0x37,0x03,0xe3,0x6e,0x8e,0x5b,0x4b,0xc9,0xb4,0xbb,0x4f,0x04,0x23,0x3f,0x17,0x80,0xaf,0x72,0x57,0xf0,0x8b,0xa4,0xb7,0x34,0xdf,0x46,0x2e,0xbf,0xb5,0x8f,0x77,0x15,0x1a,0xf5,0xc9,0x41,0x53,0x5b,0x39,0xb0,0xdf,0xb7,0x8d,0x0d,0x0c,0x18,0xe5,0x5f,0x65,0x53,0x53,0xd5,0xc4,0x82,0xaf,0x3d,0x8e,0x69,0x7e,0xc1,0xf2,0x3c,0x65,0xe9,0xff,0x85,0xc6,0x42,0xd7,0x55,0x9a,0xf6,0x8d,0x90,0x74,0xed,0xd7,0xd9,0xdb,0x41,0x14,0x11,0x39,0xa3,0xa3,0x91,0x93,0x1b,0x00,0xcb,0xff,0x7b,0x79,0x4a,0x30,0xd3,0xc3,0xbf,0x82,0x34,0x28,0x14,0xe4,0x77,0x8e,0x63,0x2e,0x8f,0xc1,0xc4,0xcd,0x4d,0x23,0x50,0x35,0x9c,0x83,0x66,0x71,0x1c,0x8e,0xab,0xb6,0x3a,0x3d,0xf7,0x63,0xdd,0xdb,0xdc,0x04,0x80,0xc1,0x94,0x5f,0x25,0x5c,0x50,0x20,0xac,0x96,0xb2,0xa0,0x09,0x08,0xe5,0xf3,0x62,0x59,0x51,0x5f,0xc4,0x39,0xc9,0x8c,0x1e,0x3b,0x03,0xe3,0x90,0xee,0x11,0xd6,0xae,0xca,0xc7,0xa3,0x2b,0x4c,0x30,0x1a,0x91,0xae,0x9c,0x61,0xf8,0xd0,0xc0,0xda,0x45,0x4f,0x32,0x35,0xa6,0xa5,0x9a,0x8e,0x19,0x11,0xe8,0xe1,0x69,0x64,0x38,0x47,0x31,0xb8,0x96,0x8b,0x09,0x3b,0x0b,0xef,0x40,0x67,0x7c,0x5e,0xd8,0xce,0x82,0xba,0x39,0x27,0x07,0x60,0xf7,0x1c,0x01,0x71,0xea,0xf6,0xc4,0xac,0x5d,0x42,0x34,0x20,0x92,0xbb,0x98,0x6f,0xe8,0x11,0xf6,0xc5,0x7e,0x47,0x5e,0x26,0xa3,0xb4,0xe7,0xf6,0xb7,0x59,0xfd,0xe0,0x79,0x6f,0x4e,0x50,0xd1,0xc6,0xb8,0x86,0x39,0x90,0x70,0xe6,0x74,0x9f,0x65,0x0a,0xc9,0xfc,0x0f,0xcf,0x6a,0x2f,0x60,0x24,0xec,0xe6,0x0c,0x14,0x81,0xc9,0xe6,0xba,0xc4,0x29,0x3c,0x30,0xb1,0xa6,0x8e,0x63,0x11,0x04,0xe6,0xc7,0x4e,0x6e,0x56,0x2c,0xa8,0xd1,0xb6,0x85,0x0e,0x0e,0x1c,0xe6};
            camSc->executeInNewThread(RBX::Security::RobloxGameScript_, ProtectedString::fromBytecode(std::string((const char*)kShiftBlob, sizeof(kShiftBlob))), "ShiftLock");
            dprintf("camdbg: diagnostic script started\n");
        }
        else dprintf("camdbg: no ScriptContext\n");
    }
    catch (std::exception& e)
    {
        dprintf("camdbg: failed to start: %s\n", e.what());
    }
	
    struct ExitVerb : Verb
    {
        XboxPlatform* platform;
        ExitVerb( XboxPlatform* plt, DataModel* dm ) : Verb(dm, "Exit"), platform(plt) {}
        virtual void doIt(IDataState*) override { platform->marshaller->submit( [=]() -> void { platform->requestGameShutdown(false); } ); }
    };
    exitVerb = new ExitVerb(this, game->getDataModel().get());

    initVoiceChatPoller();

    return GameStart_OK;
}

void XboxPlatform::switchView( RBX::Game* to )
{
    // 0 = AppShell (intro), 1 = Game. Resolved out here and threaded through both lambdas:
    // MSVC rejects a lambda nested inside the marshaller lambda when it captures a variable
    // declared in that outer lambda (C2440), which is what the old block-local
    // `enum ViewType` + `gameType` did.
    const int gameType = (to == intro) ? 0 : 1;

    marshaller->execute( 
        [this, to, gameType]()
        {
			// reset vibration to 0 whenever we switch datamodels
			if (controller)
			{
				shared_ptr<RBX::Reflection::Tuple> tuple(new RBX::Reflection::Tuple(1));
				tuple->values[0] = 0.0f;

				controller->setVibrationMotor(InputObject::TYPE_GAMEPAD1, RBX::HapticService::MOTOR_LARGE, tuple);
				controller->setVibrationMotor(InputObject::TYPE_GAMEPAD1, RBX::HapticService::MOTOR_SMALL, tuple);
				controller->setVibrationMotor(InputObject::TYPE_GAMEPAD1, RBX::HapticService::MOTOR_LEFTTRIGGER, tuple);
				controller->setVibrationMotor(InputObject::TYPE_GAMEPAD1, RBX::HapticService::MOTOR_RIGHTTRIGGER, tuple);
			}

            // unbind
            if (current)
            {
                TaskScheduler::singleton().removeBlocking(renderJob, boost::bind( &Marshaller::processEvents, marshaller ) );
                DataModel::LegacyLock lock( current->getDataModel().get(), DataModelJob::Write);
				if (RBX::Soundscape::SoundService* soundService = RBX::ServiceProvider::create<RBX::Soundscape::SoundService>(current->getDataModel().get()))
				{
					soundService->setMasterVolumeFadeOut(500.0f);
				}
                view->bindWorkspace(0);
                renderJob.reset();
			}

            current = to;

            if (current)
            {
				DataModel::LegacyLock lock( current->getDataModel().get(), DataModelJob::Write);			
				if (RBX::Soundscape::SoundService* soundService = RBX::ServiceProvider::create<RBX::Soundscape::SoundService>(current->getDataModel().get()))
				{
					soundService->setMasterVolumeFadeIn(1000.0f);
				}
                view->bindWorkspace(current->getDataModel());
                renderJob.reset(new RenderJob(view, marshaller));
                TaskScheduler::singleton().add(renderJob);
                controller->setDataModel( current->getDataModel() );
				
                // this event is purposely fired on intro (appshell) in both cases.
                intro->getDataModel()->submitTask(
                    [gameType](DataModel* dm) -> void
                    {
                        if (PlatformService* ps = ServiceProvider::find<PlatformService>(dm))
                            ps->viewChanged(gameType);
                    },
                DataModelJob::Write );
                
                if (gameType == 0) // AppShell
                {
                    boost::thread( [=]()-> void {
                        RBX::HttpPlatformImpl::Cache::CacheCleanOptions opt;
                        opt.numFilesRequiredBeforeCleaning = 5000;
                        opt.numFilesToKeep = 4000;
                        opt.numGigaBytesAvailableTrigger = 1;
                        opt.flagCleanUpBasedOnMemory = true;
                        RBX::HttpPlatformImpl::Cache::cleanCache(opt);
                    } ).detach(); 
                }
            }
        }
    );

    setRichPresence();
}


// used in DeviceD3D11aux.cpp
std::pair<unsigned int, unsigned int> xboxPlatformGetRenderSize_Hack(void* h)
{
    RBXASSERT(h);
    return reinterpret_cast<XboxPlatform*>(h)->getRenderSize();
}

///////////////////////////////////////////////////////////////////////////////
// Purchase
///////////////////////////////////////////////////////////////////////////////
int	XboxPlatform::fetchInventoryInfo(shared_ptr<Reflection::ValueArray> values)
{
	// Inventory feature removed: XSAPI 2018 exposes no InventoryService at all, so
	// there is nothing to query. PlatformService::fetchInventoryInfo is pure virtual,
	// so the override stays but reports failure.
	dprintf("fetchInventoryInfo: inventory is not supported on UWP\n");
	return -1;
}
int XboxPlatform::fetchCatalogInfo(shared_ptr<Reflection::ValueArray> values)
{
	// Catalog feature removed: XSAPI 2018 exposes no CatalogService, so there is
	// nothing to browse. PlatformService::fetchCatalogInfo is pure virtual, so the
	// override stays but reports failure.
	dprintf("fetchCatalogInfo: catalog is not supported on UWP\n");
	return 0;
}


void XboxPlatform::sendConsumeAllRequest(bool is_purchase)
{
	dprintf("SendingConsumeAllRequest...\n");

	Microsoft::Xbox::Services::System::XboxLiveUser^ user = currentUser;
	Microsoft::Xbox::Services::XboxLiveContext^ xbliveContext =xboxLiveContext;

	concurrency::create_task( [user, xbliveContext, is_purchase, this] () 
	{
		if(InterlockedCompareExchange(&consumeAllFlag, 1, 0))
		{
			return;
		}

		std::string consumeAllUrl = kApiUrl + kConsumeInventoryEnpoint;
		std::string userhash = getXboxUserHash(user); //need to update to controller user when we set it up
		std::wstring wxuid = user->XboxUserId->Data(); //need to update to controller user when we set it up
		PlatformPurchaseResult retval = PurchaseResult_Error;

		bool doConsumeAll;
		const int max_attempts = 7;

		for(int curr_attempt = 0; curr_attempt < max_attempts;curr_attempt++)
		{
			if (!user || !xboxLiveContext)
			{
				break;
			}

			unsigned sleeptime = 1000;
			sleeptime = sleeptime << curr_attempt;
			Sleep(sleeptime);
			
			doConsumeAll = false;

			if(!doConsumeAll) 
				break;

			Http http(consumeAllUrl);
			
			http.additionalHeaders["xbl-authz-actor-10"] = userhash;
			http.additionalHeaders["xuid"] = std::string(wxuid.begin(), wxuid.end());
						
			retval = PurchaseResult_Error;

			std::string response;

			try
			{
				response.clear();
				std::string randomstr;
				std::stringstream inputStream = std::stringstream(randomstr);
				http.post(inputStream, Http::kContentTypeDefaultUnspecified, false, response);

				dprintf("consumeAll Transaction: %s\n", response);

				if(response.compare("OK") == 0)
				{
					retval = PurchaseResult_RobuxUpdated;
					continue;
				}else if(response.compare("Failed") == 0)
				{
					retval = PurchaseResult_ConsumeRequestFail;
					continue;
				}
				else if(response.compare("Retry") == 0)
				{
					// nothing special todo except follow the flow
				}
				else if(!is_purchase)
				{
					dprintf("ConsumeAll called from Login: continue without retries\n");
					retval = PurcahseResult_NoActionNeeded;
					break;				
				}
			}
			catch(const RBX::http_status_error& e)
			{
				dprintf("sendConsumeAllRequest httpStatusError: %d\n", e.statusCode);
			}
			catch( const std::exception& e )
			{
				dprintf("Http error: %s\n", e.what());
			}

			if(curr_attempt == max_attempts)
				dprintf("sendConsumeAllRequest() out of retries\n");
	
		}

		intro->getDataModel()->submitTask(
			[retval](DataModel* dm) -> void
		{
			ServiceProvider::find<PlatformService>(dm)->robuxAmountChangedSignal((int)retval);
		},
			DataModelJob::Write );

		InterlockedExchange(&consumeAllFlag, 0);
	});
}

RBX::PlatformPurchaseResult XboxPlatform::requestPurchase(const std::string& productId)
{
	// Catalog feature removed: XSAPI 2018 has no CatalogService, so there is no signed
	// offer to hand to purchaseItem for this product id.
	dprintf("requestPurchase: catalog is not supported on UWP (productId %s)\n", productId.c_str());
	return RBX::PurchaseResult_Error; // no items found with given product id
}

bool XboxPlatform::setRichPresence()
{
    if (xboxLiveContext)
    {
        Platform::String^ presenceId = (current == intro) ? "Browsing" : "Playing";

        Microsoft::Xbox::Services::Presence::PresenceData^ presenceData = ref new Microsoft::Xbox::Services::Presence::PresenceData(
            Microsoft::Xbox::Services::XboxLiveAppConfiguration::SingletonInstance->ServiceConfigurationId, presenceId);
		XboxLiveContext^ xblContext = xboxLiveContext;
        async(xblContext->PresenceService->SetPresenceAsync(true, presenceData)).complete(
            []() -> void
            {
                dprintf("Rich presence set\n");
            } 
        ).detach();
    }

    return false;
}

///////////////////////////////////////////////////////////////////////////////
// Authorization/Login/Network
///////////////////////////////////////////////////////////////////////////////
void XboxPlatform::returnToEngagementScreen(ReturnToEngageScreenStatus status)
{
	if(InterlockedCompareExchange(&returnToEngagementFlag, 1, 0))
	{
		return;
	}

	controller->resetControllerGuidMap();

	marshaller->waitEvents();
	// job removal can lock up when  we are coming back from suspension
	removeValidSessionPoller();
	requestGameShutdown(false);

	multiplayerManager.reset();
	currentUser = nullptr;
	currentController = nullptr;

	// Send an event to XboxLive to tell them player Session has ended
	if(xboxLiveContext) 
		xbEventPlayerSessionEnd();

	xboxLiveContext = nullptr;

	ReturnToEngageScreenStatus status2 = status;
	intro->getDataModel()->submitTask(
		[status2](DataModel* dm) -> void
	{
		ServiceProvider::find<PlatformService>(dm)->userAccountChangeSignal((int)status2);
	},
		DataModelJob::Write );

	InterlockedExchange(&returnToEngagementFlag, 0);
}

void XboxPlatform::initializeNetworkConnectionEventHandlers()
{
	Windows::Networking::Connectivity::NetworkInformation::NetworkStatusChanged +=
		ref new Windows::Networking::Connectivity::NetworkStatusChangedEventHandler(
		[this] ( Platform::Object^ )
        {
			auto internetprofile = Windows::Networking::Connectivity::NetworkInformation::GetInternetConnectionProfile();
			if( internetprofile )
			{
				switch(internetprofile->GetNetworkConnectivityLevel())
				{
				// NetworkConnectivityLevel::XboxLiveAccess was an XDK-only value - UWP's enum
				// is only None/LocalAccess/ConstrainedInternetAccess/InternetAccess, and
				// InternetAccess is the closest equivalent, so it falls through to that case.
				case Windows::Networking::Connectivity::NetworkConnectivityLevel::InternetAccess:
					// we have internet access and all tokens have been authenticated for xbox live
					return; 
					// the remaining cases mean we can't connect to the internet 
				case Windows::Networking::Connectivity::NetworkConnectivityLevel::LocalAccess:
					{
						intro->getDataModel()->submitTask(
							[](DataModel* dm) -> void
							{
								ServiceProvider::find<PlatformService>(dm)->networkStatusChangedSignal("LocalAccessOnly");
							},
							DataModelJob::Write );
						return;
					}
				case Windows::Networking::Connectivity::NetworkConnectivityLevel::ConstrainedInternetAccess:
					{
						intro->getDataModel()->submitTask(
							[](DataModel* dm) -> void
							{
								ServiceProvider::find<PlatformService>(dm)->networkStatusChangedSignal("ConstrainedInternet");
							},
							DataModelJob::Write );
						return;
					}
				case Windows::Networking::Connectivity::NetworkConnectivityLevel::None:
					{
						intro->getDataModel()->submitTask(
							[](DataModel* dm) -> void
							{
								ServiceProvider::find<PlatformService>(dm)->networkStatusChangedSignal("NoInternetConnection");
							},
							DataModelJob::Write );
						return;
					}
				default:
					break;
				}


			}
			// if there is any connection error, we prompt the user to check their connection
	    }
    );
}

void XboxPlatform::storeLocalGamerPicture(XboxLiveContext^ xboxLiveContext)
{
	// XDK's XboxLiveUser::DisplayInfo->GetGamerPictureAsync() / GetPictureResult /
	// Windows.Xbox.System::UserPictureSize have no UWP successor: XSAPI's XboxLiveUser
	// exposes no DisplayInfo and the winmd carries no gamer-picture API at all. Without it
	// gamerpic.png is never refreshed and the UI keeps its default avatar.
	(void)xboxLiveContext;
}

Microsoft::Xbox::Services::System::XboxLiveUser^ XboxPlatform::getActiveUser()
{
	Microsoft::Xbox::Services::System::XboxLiveUser^ newActiveUser = nullptr;
	bool waitingForAButton = true;
	bool didGetGamepad = true;

	while (waitingForAButton)
	{
		IVectorView<Windows::Gaming::Input::Gamepad^>^ gamepads = Windows::Gaming::Input::Gamepad::Gamepads;
		if (gamepads->Size)
		{
			for (unsigned int i = 0; i < gamepads->Size; i++)
			{
				Windows::Gaming::Input::Gamepad^ gamepad = gamepads->GetAt(i);
				Windows::Gaming::Input::GamepadReading gr = gamepad->GetCurrentReading();
				if(int(static_cast<unsigned int>(gr.Buttons) & static_cast<unsigned int>(GamepadButtons::A)))
				{
					currentController = gamepad;

					// UWP Gamepads carry no User, so "is this pad signed in" collapses to
					// "is the title-level XboxLiveUser signed in".
					if (!currentUser || !currentUser->IsSignedIn)
					{
						Microsoft::Xbox::Services::System::XboxLiveUser^ signedIn = tryToSignInActiveUser(gamepad);
						if (signedIn)
						{
							currentUser = signedIn;
							waitingForAButton = false;
						}
					}
					else
					{
						// UWP Gamepads carry no Id; identity is their index in Gamepads.
						controller->remapXboxLiveIdToRBXGamepadId(currentUser->XboxUserId, (unsigned long long)i, RBX::InputObject::TYPE_GAMEPAD1);
						waitingForAButton = false;
					}

					if (!waitingForAButton)
					{
						newActiveUser = currentUser;

						// wait to break until we get a button up (fixes issues with UI button press)
						Windows::Gaming::Input::GamepadReading gr = gamepad->GetCurrentReading();
						while (int(static_cast<unsigned int>(gr.Buttons) & static_cast<unsigned int>(GamepadButtons::A)))
						{
							Sleep(1);
							gr = gamepad->GetCurrentReading();
						}

						break;
					}
				}
			}
		}

		if (waitingForAButton)
		{
			Sleep(1);
		}
	}

	return newActiveUser;
}

void XboxPlatform::attemptToSignActiveUserIn(std::string userToSignIn, Windows::Gaming::Input::Gamepad^ controllerToUse)
{
	current->getDataModel()->submitTask([=](...)
	{
		if(PlatformService* p = ServiceProvider::find<RBX::PlatformService>(current->getDataModel().get()))
			p->lostActiveUser(userToSignIn);
	}
	, DataModelJob::Write);

	boost::thread([=]()
	{
		Microsoft::Xbox::Services::System::XboxLiveUser^ activeUser = getActiveUser();
		if(!activeUser || !activeUser->Gamertag)
		{
			dprintf("attemptToSignActiveUserIn: no active user to announce\n");
			returnToEngagementScreen(ReturnToEngage_SignOut);
			return;
		}

		Platform::String^ displayName = activeUser->Gamertag;
		std::string displayNameString = ws2s(displayName->Data());

		shared_ptr<RBX::DataModel> dm = current->getDataModel();
		dm->submitTask([=](...)
		{
			if(PlatformService* p = ServiceProvider::find<RBX::PlatformService>(dm.get()))
				p->gainedActiveUser(displayNameString);
		}
		, DataModelJob::Write);

		if (!currentUser || !isStringEqual(activeUser->XboxUserId, currentUser->XboxUserId))
		{
			returnToEngagementScreen(ReturnToEngage_SignOut);
		}
	} ).detach();
}


void XboxPlatform::attemptToReconnectController(std::string userToSignIn)
{
	controller->resetControllerGuidMap();

	current->getDataModel()->submitTask([=](...)
	{
		if(PlatformService* p = ServiceProvider::find<RBX::PlatformService>(current->getDataModel().get()))
			p->lostUserGamepad(userToSignIn);
	}
	, DataModelJob::Write);

	boost::thread([=]() 
	{ 
		Microsoft::Xbox::Services::System::XboxLiveUser^ activeUser = getActiveUser();

		Platform::String^ displayName = activeUser->Gamertag;
		std::string displayNameString = ws2s(displayName->Data());

		shared_ptr<RBX::DataModel> dm = current->getDataModel();
		dm->submitTask([=](...)
		{
			if(PlatformService* p = ServiceProvider::find<RBX::PlatformService>(dm.get()))
				p->gainedUserGamepad(displayNameString);
		}
		, DataModelJob::Write); 

        if (!currentUser || activeUser->XboxUserId != currentUser->XboxUserId)
		{
			returnToEngagementScreen(ReturnToEngage_ControllerChange);
		}

	} ).detach();
    
}

Microsoft::Xbox::Services::System::XboxLiveUser^ XboxPlatform::tryToSignInActiveUser(Windows::Gaming::Input::Gamepad^ controllerToUse)
{
	trySignInOnActivation = false;

	if (!controllerToUse)
	{
		return nullptr;
	}

	// SystemUI::ShowAccountPickerAsync is gone on UWP - XboxLiveUser::SignInAsync is the
	// equivalent, and it needs a dispatcher (this runs off the UI thread, so MainView's).
	if(!currentUser)
	{
		currentUser = createDefaultXboxLiveUser();
	}
	if(!currentUser)
	{
		return nullptr;
	}
	if(!trySignInUser(currentUser))
	{
		dprintf("tryToSignInActiveUser: SignInAsync failed\n");
		return nullptr;
	}

	// UWP Gamepads carry neither User nor Id: the signed-in identity is the title-level
	// XboxLiveUser, and a pad's identity is its index in Gamepad::Gamepads.
	if ( !currentUser || !currentUser->IsSignedIn )
	{
		return nullptr;
	}

	controller->remapXboxLiveIdToRBXGamepadId(currentUser->XboxUserId,
		(unsigned long long)controller->getRbxGamepadIntFromGamepad(controllerToUse), InputObject::TYPE_GAMEPAD1);

	return currentUser;
}

std::vector<Windows::Gaming::Input::Gamepad^> XboxPlatform::getGamepadsForCurrentUser()
{
	// UWP Gamepads carry no user identity, so "the current user's pads" is just every
	// connected pad. (This function has no callers; kept for API parity.)
	std::vector<Windows::Gaming::Input::Gamepad^> gamepads;
	IVectorView<Windows::Gaming::Input::Gamepad^>^ pads = Windows::Gaming::Input::Gamepad::Gamepads;
	for(unsigned int i = 0; i < pads->Size; i++)
	{
		gamepads.push_back(pads->GetAt(i));
	}
	return gamepads;
}

void XboxPlatform::handleCurrentControllerChanged()
{
	currentController = nullptr;
	if (controller) controller->resetControllerGuidMap();
	// Better16 sign-in has no Xbox user: nothing to re-pair, keep running
	if (!currentUser) return;

	Platform::String^ displayName = currentUser->Gamertag;
	std::string displayNameString = ws2s(displayName->Data());

	attemptToReconnectController(displayNameString);
}

void XboxPlatform::initializeAuthEventHandlers()
{
	// UWP/XSAPI replacements, and the gaps:
	//  - User::UserDisplayInfoChanged has no replacement: XSAPI publishes no display-info
	//    change event, so the gamertag-change -> ReturnToEngage_DisplayInfoChange reaction
	//    has no source and storeLocalGamerPicture is no longer re-run from here.
	//  - User::SignInCompleted has no replacement: sign-in is now explicit (XboxLiveUser::
	//    SignInAsync from the account picker), and the context/multiplayer/voice-chat setup
	//    it performed is done by authAndInitUser().
	//  - Controller::ControllerPairingChanged has no replacement: UWP Gamepad carries no
	//    user, so a pad can never be re-paired to a different account.
	Microsoft::Xbox::Services::System::XboxLiveUser::SignOutCompleted += ref new EventHandler<Microsoft::Xbox::Services::System::SignOutCompletedEventArgs^ >( [=]( Platform::Object^ , Microsoft::Xbox::Services::System::SignOutCompletedEventArgs^ args )
	{
		dprintf("SignOutCompleted Event\n");
		if(currentUser && args->User && args->User->XboxUserId == currentUser->XboxUserId && currentController)
		{
			if(multiplayerManager)
				multiplayerManager->stopMultiplayerListeners();
			multiplayerManager.reset();

			if(xboxLiveContext && game == current)
			{
				Platform::String^ displayName = currentUser->Gamertag;
				attemptToSignActiveUserIn(ws2s(displayName->Data()), currentController);
			}
			else
			{
				returnToEngagementScreen(ReturnToEngage_SignOut);
			}
			xboxLiveContext = nullptr;
		}
	} );


	// UWP Gamepad::GamepadRemoved is EventHandler<Gamepad ^> - the pad itself is the second
	// argument - and pads carry no Id, so identity is the index XboxGameController tracks.
	Windows::Gaming::Input::Gamepad::GamepadRemoved += ref new EventHandler<Windows::Gaming::Input::Gamepad^ >( [=]( Platform::Object^ , Windows::Gaming::Input::Gamepad^ args )
	{
		dprintf("GamepadRemoved Event\n");
		if (currentController && args == currentController)
		{
			currentController = nullptr;
			handleCurrentControllerChanged();
		}
	} );
}

void XboxPlatform::setGameProgress()
{ 
	if(!xboxLiveContext) return;

    int titleId = ServiceProvider::find<PlatformService>(intro->getDataModel().get())->getTitleId();
	XboxLiveContext^ xblcontext = xboxLiveContext;
    // Get gamerscore that this user had collected
    async(xblcontext->AchievementService->GetAchievementsForTitleIdAsync(currentUser->XboxUserId, titleId, AchievementType::All, false, AchievementOrderBy::Default, 0, 100))
    .complete(
        [=](AchievementsResult^ achievements) -> void
        {
            int usersGamerscore = 0;
            for( Achievement^ achievement : achievements->Items )
            {
                if (achievement->ProgressState == AchievementProgressState::Achieved)
                {
                    for( AchievementReward^ reward : achievement->Rewards )
                    {
                        if (reward->RewardType == AchievementRewardType::Gamerscore)
                        {
                            int rewardValue = _wtoi(reward->Data->Data()); 
                            usersGamerscore += rewardValue;
                        }
                    }
                }
            }

            double gameProgress = (double)usersGamerscore * 0.1;
            xboxEvents_send(xblcontext, "GameProgress", &gameProgress);
        }
    ).detach();   
}

// reentrant
RBX::AwardResult XboxPlatform::awardAchievement(const std::string& eventName)
{
    RBX::AwardResult res = xboxEvents_send(xboxLiveContext, eventName.c_str());
    
    setGameProgress();

    return res;
}

// reentrant
RBX::AwardResult XboxPlatform::setHeroStat(const std::string& eventName, double* value)
{
    return xboxEvents_send(xboxLiveContext, eventName.c_str(), value);
}

//////////////////////////////////////////////////////////////////////////
AccountAuthResult httpErrorToAccountLinkResult(const std::string& status)
{
	// this looks terrible. needs a better way to approach this
	
	if(status.compare("SignUpDisabled") == 0)
		return AccountAuth_SignUpDisabled;
	else if(status.compare("Flooded") == 0)
		return AccountAuth_Flooded;
	else if(status.compare("LeaseLocked") == 0)
		return AccountAuth_LeaseLocked;
	else if(status.compare("AccountLinkingDisabled") == 0)
		return AccountAuth_AccountLinkingDisabled;
	else if(status.compare("InvalidRobloxUser") == 0)
		return AccountAuth_InvalidRobloxUser;
	else if(status.compare("RobloxUserAlreadyLinked") == 0)
		return AccountAuth_RobloxUserAlreadyLinked;
	else if(status.compare("XboxUserAlreadyLinked") == 0)
		return AccountAuth_XboxUserAlreadyLinked;
	else if(status.compare("IllegalChildAccountLinking") == 0)
		return AccountAuth_IllegalChildAccountLinking;
	else if(status.compare("InvalidPassword") == 0)
		return AccountAuth_InvalidPassword;
	else if(status.compare("UsernamePasswordNotSet") == 0)
		return AccountAuth_UsernamePasswordNotSet;
	else if(status.compare("Already Taken") == 0)
		return AccountAuth_UsernameAlreadyTaken;
	else if(status.compare("InvalidCredentials") == 0)
		return AccountAuth_InvalidCredentials;
	else
	{
		dprintf("Unknown AccountLink error: %s", status);
		return AccountAuth_Error;
	}
}

AccountAuthResult XboxPlatform::xboxAuthHttpHelper( const std::string& url, std::string* response, bool isPost){
	if(currentUser==nullptr)
	{
		if (!LiveBypassed)
		{
			dprintf("xboxAuthHttpHelper: currentUserNotKnown not init\n");
			return AccountAuth_NoUserDetected;
		}
	}

	try // exceptions are all over the place and there's no escape
	{
		//TODO: this needs some cleanup, maybe move the setting userId to another function?
		Http http(url);
		if(currentUser)
		{
			http.additionalHeaders["xbl-authz-actor-10"] = getXboxUserHash(currentUser);
		}

		std::stringstream inputStream = std::stringstream(*response);
		if(isPost && url.find("/mobileapi/userinfo") == std::string::npos && url.find("/users/authenticated") == std::string::npos)
        {
			http.post(inputStream, Http::kContentTypeDefaultUnspecified, false, *response);
		}
        else
        {
			http.get(*response);
		}
		{
			const std::string emptyThumb = "\"ThumbnailUrl\":\"\"";
			size_t tpos = response->find(emptyThumb);
			size_t ipos = response->find("\"UserID\":");
			if (tpos != std::string::npos && ipos != std::string::npos)
			{
				int uid = atoi(response->c_str() + ipos + 9);
				if (uid > 0)
					response->replace(tpos, emptyThumb.size(), format("\"ThumbnailUrl\":\"%sThumbs/Head.ashx?x=150&y=150&userId=%d\"", kBaseUrl, uid));
			}
		}
		dprintf("xboxAuthHttpHelper Response: %s\n", response->c_str());
	}
	catch (const RBX::http_status_error& e){
		dprintf("Http status Error: %d : %s\n", e.statusCode, response->c_str());
		return AccountAuth_HttpErrorDetected;
	}
	catch (Platform::COMException ^e){
		if (e->HResult == 0x87DD0021) 
		{
			dprintf("FAILED UserAuth COMException: [0x%x] (%S): endpoint does not need authToken...\n", e->HResult, e->Message->Data());		
		}
		else if( e->HResult == 0x8015dc12)
		{
			dprintf("FAILED UserAuth COMException: [0x%x] (%S): Check that you are using the correct SandBoxID...\n", e->HResult, e->Message->Data());		
		}
		else
		{
			dprintf("FAILED UserAuth COMException: [0x%x] (%S)\n", e->HResult, e->Message->Data());		
		}
		return AccountAuth_HttpErrorDetected;
	}
	catch ( Platform::Exception ^e )
	{
		dprintf( "FAILED UserAuth Exception: [0x%x] (%S)\n", e->HResult, e->Message->Data());
		return AccountAuth_Error;
	} 
	catch (const std::exception& e)
	{
		dprintf("Error: %s", e.what());
		return AccountAuth_Error;
	}
	return AccountAuth_Success; 
}

static void saveLiveBypassCredentials(const std::string& username, const std::string& password)
{
	try
	{
		auto values = Windows::Storage::ApplicationData::Current->LocalSettings->Values;
		values->Insert("LiveBypassUsername", ref new Platform::String(s2ws(&username).c_str()));
		values->Insert("LiveBypassPassword", ref new Platform::String(s2ws(&password).c_str()));
		dprintf("saveLiveBypassCredentials: saved for '%s'\n", username.c_str());
	}
	catch(Platform::Exception^ e)
	{
		dprintf("saveLiveBypassCredentials: failed [0x%x]\n", (int)e->HResult);
	}
}

static void clearLiveBypassCredentials()
{
	try
	{
		auto values = Windows::Storage::ApplicationData::Current->LocalSettings->Values;
		values->Remove("LiveBypassUsername");
		values->Remove("LiveBypassPassword");
		dprintf("clearLiveBypassCredentials: cleared\n");
	}
	catch(Platform::Exception^ e)
	{
		dprintf("clearLiveBypassCredentials: failed [0x%x]\n", (int)e->HResult);
	}
}

static bool loadLiveBypassCredentials(std::string& username, std::string& password)
{
	try
	{
		auto values = Windows::Storage::ApplicationData::Current->LocalSettings->Values;
		auto u = dynamic_cast<Platform::String^>(values->Lookup("LiveBypassUsername"));
		auto p = dynamic_cast<Platform::String^>(values->Lookup("LiveBypassPassword"));
		if(!u || !p)
		{
			return false;
		}
		username = ws2s(u->Data());
		password = ws2s(p->Data());
		return !username.empty() && !password.empty();
	}
	catch(Platform::Exception^ e)
	{
		dprintf("loadLiveBypassCredentials: failed [0x%x]\n", (int)e->HResult);
		return false;
	}
}

int XboxPlatform::performAccountLink(const std::string& accountName, const std::string& password, std::string* response)
{
	dprintf("Attempting to AccountLink %s...\n", accountName);

	std::string url = loginUrl();
	AccountAuthResult retval = AccountAuth_Success;
	{
		// Better16 /login/v1: try body formats until the server accepts one
		struct J { static std::string esc(const std::string& v) { std::string o; for (size_t i = 0; i < v.size(); i++) { char c = v[i]; if (c == '"' || c == '\\') o += '\\'; o += c; } return o; }
		           static std::string url(const std::string& v) { std::string o; char b[4]; for (size_t i = 0; i < v.size(); i++) { unsigned char c = (unsigned char)v[i]; if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { sprintf_s(b, "%%%02X", c); o += b; } } return o; } };
		std::string bodies[3];
		const std::string* types[3] = { &Http::kContentTypeUrlEncoded, &Http::kContentTypeApplicationJson, &Http::kContentTypeApplicationJson };
		bodies[0] = "username=" + J::url(accountName) + "&password=" + J::url(password);
		bodies[1] = "{\"username\":\"" + J::esc(accountName) + "\",\"password\":\"" + J::esc(password) + "\"}";
		bodies[2] = "{\"Username\":\"" + J::esc(accountName) + "\",\"Password\":\"" + J::esc(password) + "\"}";
		retval = AccountAuth_Error;
		for (int k = 0; k < 3; k++)
		{
			try
			{
				Http http(url);
				std::stringstream in(bodies[k]);
				std::string out;
				http.post(in, *types[k], false, out);
				*response = out;
				dprintf("AccountLink[%d] ok: %s\n", k, out.c_str());
				if (out.find("TwoStepRequired") != std::string::npos && out.find("true") != std::string::npos)
				{
					*response = "InvalidCredentials";
					retval = AccountAuth_InvalidCredentials;
					break;
				}
				retval = AccountAuth_Success;
				break;
			}
			catch (const RBX::http_status_error& e)
			{
				dprintf("AccountLink[%d] http %d: %s\n", k, e.statusCode, e.what());
				*response = "InvalidCredentials";
				retval = AccountAuth_InvalidCredentials;
				if (e.statusCode == 401 || e.statusCode == 403) break;
			}
			catch (const std::exception& e)
			{
				dprintf("AccountLink[%d] error: %s\n", k, e.what());
				retval = AccountAuth_Error;
			}
		}
	}

	if(retval ==  AccountAuth_Success){
		AccountAuthResult initResult = authAndInitUser();
		if(initResult == AccountAuth_Success && LiveBypassed && !currentUser)
		{
			saveLiveBypassCredentials(accountName, password);
		}
		return initResult;
	}else{
		return httpErrorToAccountLinkResult(*response);
	}
}


int XboxPlatform::performUnlinkAccount(std::string* response)
{
	dprintf("Attempting to UnlinkAccount...\n");
	AccountAuthResult status = performHasRobloxCredentials();

	if (status == AccountAuth_Success)
	{
		std::string url = kApiUrl + kUnlinkAccountEndpoint;
		status = xboxAuthHttpHelper(url, response, true);

		if (status == AccountAuth_Success)
		{
			clearLiveBypassCredentials();
			returnToEngagementScreen(ReturnToEngage_UnlinkSuccess);
		}
		else
		{
			status = httpErrorToAccountLinkResult(*response);
		}
	}

	return status;
}


int XboxPlatform::performSetRobloxCredentials( const std::string& accountName, const std::string& password, std::string* response)
{
	dprintf("Attempting to setRobloxCredentials of %s...\n", accountName);

	std::string url = kApiUrl + kXboxSetRobloxUsernamePasswordEndpoint;
	url = url + "?username=" + accountName + "&password=" + password;
	AccountAuthResult retval = xboxAuthHttpHelper(url, response, true);

	if(retval ==  AccountAuth_Success){
		//clean up before re-auth
		marshaller->waitEvents();
		removeGenericDataModelJob(validSessionPoller, [=]() { marshaller->processEvents(); } );

		multiplayerManager.reset();
		xboxLiveContext = nullptr;
		AccountAuthResult initResult = authAndInitUser();
		if(initResult == AccountAuth_Success && LiveBypassed && !currentUser)
		{
			saveLiveBypassCredentials(accountName, password);
		}
		return initResult;
	}else{
		return httpErrorToAccountLinkResult(*response);
	}
}

static std::string getCacheFighterString()
{
    SYSTEMTIME curTime = {0};
    GetSystemTime(&curTime);

    std::stringstream ss;
    ss << curTime.wMilliseconds;
    ss << curTime.wMinute;
    ss << curTime.wHour;
    ss << curTime.wDay;
    ss << curTime.wMonth;
    ss << curTime.wYear;

    return "cache-fighter=" + ss.str();
}

AccountAuthResult XboxPlatform::performHasLinkedAccount()
{
	dprintf("Attempting to check if hasLinkedAccount...\n");
	std::string url = kApiUrl + userInfoEndpoint();
	std::string result;
	AccountAuthResult retval = xboxAuthHttpHelper(url, &result, false);

	if(retval == AccountAuth_Success){
		boost::shared_ptr<const Reflection::ValueTable> parameters = rbx::make_shared<const Reflection::ValueTable>();
		WebParser::parseJSONTable(result, parameters);
		RBX::Reflection::ValueTable::const_iterator iter = parameters->find("hasLinkedAccount");
		if (iter != parameters->end() && iter->second.isType<bool>())
		{
			retval = iter->second.get<bool>() ? AccountAuth_Success : AccountAuth_AccountUnlinked;
		}
	}
	return retval;
}


AccountAuthResult XboxPlatform::performHasRobloxCredentials()
{
	dprintf("Attempting to check if hasRobloxCredentials...\n");
	std::string url = kApiUrl + userInfoEndpoint();
	std::string result;
	AccountAuthResult retval = xboxAuthHttpHelper(url, &result, false);

	if(retval == AccountAuth_Success){
		boost::shared_ptr<const Reflection::ValueTable> parameters = rbx::make_shared<const Reflection::ValueTable>();
		WebParser::parseJSONTable(result, parameters);
		RBX::Reflection::ValueTable::const_iterator iter = parameters->find("hasSetUsernameAndPassword");
		if (iter != parameters->end() && iter->second.isType<bool>())
		{
			retval = iter->second.get<bool>() ? AccountAuth_Success : AccountAuth_UsernamePasswordNotSet;
		}
	}
	return retval;
}

void XboxPlatform::checkValidSessionAsync()
{
	
	try{
		const std::string url = kApiUrl + userInfoEndpoint();
		Http(url).get(
			[this](std::string* r, std::exception* e)
			{
				if( http_status_error* st = dynamic_cast<http_status_error*>(e))
				{
					dprintf( "validSessionPoller: HTTP %d\n", st->statusCode );
					if(st->statusCode == 403 || st->statusCode == 401){
						returnToEngagementScreen(ReturnToEngage_InvalidSession);
					}		
				}
			}
		);

	}
	catch(std::exception& e){
		("validSessionAsyncError: %s ", e.what());
	}
}
void XboxPlatform::initValidSessionPoller()
{
	if(!xboxLiveContext || !xboxLiveContext->User->IsSignedIn) return;
	// lambda to check sessions status
	removeGenericDataModelJob(validSessionPoller, [=]()->void{marshaller->processEvents();} );
	validSessionPoller = addGenericDataModelJob( "validSessionPoller", DataModelJob::None, intro->getDataModel(), FInt::CheckValidSessionInterval*1.0f, 
		[=]()mutable -> void 
	{
		checkValidSessionAsync();
	});//lamda
}
void XboxPlatform::removeValidSessionPoller()
{
	removeGenericDataModelJob(validSessionPoller, [=]() { marshaller->processEvents(); } );
}

bool XboxPlatform::tryLiveBypassAutoLogin()
{
	std::string username, password;
	if(!loadLiveBypassCredentials(username, password))
	{
		return false;
	}

	dprintf("tryLiveBypassAutoLogin: for '%s'\n", username.c_str());
	std::string url = loginUrl();
	std::string response;
	AccountAuthResult linkResult = AccountAuth_Error;
	{
		auto enc = [](const std::string& v) -> std::string
		{
			std::string o; char b[4];
			for (size_t i = 0; i < v.size(); i++)
			{
				unsigned char c = (unsigned char)v[i];
				if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
				else { sprintf_s(b, "%%%02X", c); o += b; }
			}
			return o;
		};
		try
		{
			Http http(url);
			std::string loginBody = "username=" + enc(username) + "&password=" + enc(password);
			std::stringstream in(loginBody);
			std::string out;
			http.post(in, Http::kContentTypeUrlEncoded, false, out);
			response = out;
			dprintf("tryLiveBypassAutoLogin: login ok\n");
			linkResult = AccountAuth_Success;
		}
		catch (const RBX::http_status_error& e)
		{
			dprintf("tryLiveBypassAutoLogin: http %d\n", e.statusCode);
			response = "InvalidCredentials";
			linkResult = AccountAuth_InvalidCredentials;
		}
		catch (const std::exception& e)
		{
			dprintf("tryLiveBypassAutoLogin: error %s\n", e.what());
			linkResult = AccountAuth_Error;
		}
	}
	if(linkResult != AccountAuth_Success)
	{
		linkResult = httpErrorToAccountLinkResult(response);
	}

	if(linkResult == AccountAuth_Success || linkResult == AccountAuth_RobloxUserAlreadyLinked)
	{
		if(authAndInitUser() == AccountAuth_Success)
		{
			return true;
		}
	}

	clearLiveBypassCredentials();
	return false;
}

AccountAuthResult XboxPlatform::performAuthorization(InputObject::UserInputType gamepadId, bool unlinkedCheck)
{
	if (LiveBypassed && liveBypassEstablished)
	{
		return AccountAuth_Success;
	}
	if (LiveBypassed)
	{
		// no Xbox Live sign-in at all - only the Better16 account (saved login or prompt)
		currentUser = nullptr;
		Windows::Gaming::Input::Gamepad^ bypassPad = nullptr;
		if (gamepadId != InputObject::UserInputType::TYPE_NONE)
		{
			controller->setupGamepadHandling();
			uint64 bypassGuid = controller->getGamepadGuid(gamepadId);
			IVectorView<Windows::Gaming::Input::Gamepad^>^ bypassPads = Windows::Gaming::Input::Gamepad::Gamepads;
			for(unsigned int i = 0; i < bypassPads->Size; i++)
			{
				if((uint64)i == bypassGuid) { bypassPad = bypassPads->GetAt(i); break; }
			}
		}
		if (tryLiveBypassAutoLogin())
		{
			if (bypassPad) currentController = bypassPad;
			return AccountAuth_Success;
		}
		return AccountAuth_AccountUnlinked;
	}
	if (gamepadId == InputObject::UserInputType::TYPE_NONE)
	{
		dprintf("No gamepad, auth not possible.\n");
		return AccountAuth_MissingGamePad;
	}
	// get the user that hit the engagement button
	controller->setupGamepadHandling();
	uint64 controllerGuid = controller->getGamepadGuid(gamepadId);
	IVectorView<Windows::Gaming::Input::Gamepad^>^ gamepads = Windows::Gaming::Input::Gamepad::Gamepads;
	Windows::Gaming::Input::Gamepad^ userGamePad = nullptr;
	// UWP Gamepad has no Id, so the guid stored for a mapped pad is its Gamepads index
	for(unsigned int i = 0; i < gamepads->Size; i++)
	{
		if((uint64)i == controllerGuid)
		{
			userGamePad = gamepads->GetAt(i);
			break;
		}
	}

	if(!userGamePad )
	{
		dprintf("userGamepad is NULL\n");
		return AccountAuth_MissingGamePad;
	}

	// UWP Gamepad carries no User, so sign-in state lives on XboxLiveUser instead
	if(!currentUser || !currentUser->IsSignedIn)
	{
		dprintf("Error in userAuth: No user paired to active controller\n");
		// SystemUI::ShowAccountPickerAsync is gone on UWP - XboxLiveUser::SignInAsync is the
		// equivalent. Guests are not allowed, which SignInAsync enforces by itself.
		if(!currentUser)
		{
			currentUser = createDefaultXboxLiveUser();
		}
		if(currentUser && !trySignInUser(currentUser))
		{
			dprintf("performAuthorization: SignInAsync failed\n");
			currentUser = nullptr;
			if (LiveBypassed)
			{
				if(tryLiveBypassAutoLogin())
				{
					currentController = userGamePad;
					return AccountAuth_Success;
				}
				return AccountAuth_AccountUnlinked;
			}
			return AccountAuth_Error;
		}
	}

	if(!currentUser)
	{
		if(!xboxLiveAvailable())
		{
			if(tryLiveBypassAutoLogin())
			{
				currentController = userGamePad;
				return AccountAuth_Success;
			}
			return AccountAuth_AccountUnlinked;
		}

		dprintf("userGamepad does not have an associated user selected\n");
		return AccountAuth_NoUserDetected;
	}
	// currently only use gamepad1, should be fixed 
	currentController = userGamePad;

	AccountAuthResult authResult = AccountAuth_Error;

	//Check if linked
	if(unlinkedCheck)
	{
		authResult = performHasLinkedAccount();
		if (authResult == AccountAuth_Success)
		{
			authResult = authAndInitUser();
		}
	}
	else
	{
		authResult = authAndInitUser();
	}

	if (authResult == AccountAuth_Success && currentUser )
	{
		//todo: allow for more than controller (need this now for xbox cert)
		controller->remapXboxLiveIdToRBXGamepadId(currentUser->XboxUserId, (unsigned long long)controller->getRbxGamepadIntFromGamepad(currentController), InputObject::TYPE_GAMEPAD1);
	}

	boost::thread([=]() 
	{
		std::string trackerUrl = kApiUrl + kBrowserTrackerCookieEndpoint;
		std::string response;
		RBX::AccountAuthResult retval = xboxAuthHttpHelper(trackerUrl, &response, true);
	}).detach();

	return authResult;
}

AccountAuthResult XboxPlatform::authAndInitUser()
{
	if(!currentUser){
		if (!LiveBypassed)
		{
			return AccountAuth_NoUserDetected;
		}
	}

	dprintf("Attempting to authenticate %S...\n", (currentUser && currentUser->Gamertag) ? currentUser->Gamertag->Data() : L"(bypassed)");

	std::string strAuthUrl = kApiUrl + authEndpoint();

	std::string response;
	AccountAuthResult retval = xboxAuthHttpHelper(strAuthUrl, &response, true);

	if(retval != AccountAuth_Success)
	{
		return httpErrorToAccountLinkResult(response);
	}

	dprintf("Authen_Response: %s \n", response.c_str());

    try // exceptions are all over the place and there's no escape
    {
		// Update the userId
		std::string getUserInfoUrl = kApiUrl + userInfoEndpoint();
		
		Http userInfohttp(getUserInfoUrl);
		response.clear();
		userInfohttp.get(response);

		dprintf("UserInfoReponse: %s\n", response.c_str());
		int userId = -1;
		boost::shared_ptr<const Reflection::ValueTable> parameters = rbx::make_shared<const Reflection::ValueTable>();
		WebParser::parseJSONTable(response, parameters);
		const char* const userIdKeys[] = { "userId", "UserID", "UserId", "id" };
		for (size_t k = 0; k < 4 && userId == -1; ++k)
		{
			RBX::Reflection::ValueTable::const_iterator iter = parameters->find(userIdKeys[k]);
			if (iter == parameters->end())
				continue;
			if (iter->second.isType<int>())
				userId = iter->second.get<int>();
			else if (iter->second.isType<double>())
				userId = (int)iter->second.get<double>();
		}

		if(userId == -1) 
			dprintf("Was unable to parse userid from response\n");

		{
			auto balanceOf = [&](const char* key, int fallback) -> int
			{
				RBX::Reflection::ValueTable::const_iterator it = parameters->find(key);
				if (it == parameters->end())
					return fallback;
				if (it->second.isType<int>())
					return it->second.get<int>();
				if (it->second.isType<double>())
					return (int)it->second.get<double>();
				return fallback;
			};
			gB16Robux = balanceOf("RobuxBalance", balanceOf("robux", balanceOf("Robux", -1)));
			gB16Tickets = balanceOf("TicketsBalance", balanceOf("tickets", 0));

			if (gB16Robux < 0 && userId > 0)
			{
				const std::string base = kBaseUrl;
				const std::string urls[] = {
					kApiUrl + "/currency/balance",
					base + "currency/balance",
					base + "v1/users/" + std::to_string(userId) + "/currency",
					kApiUrl + "/v1/users/" + std::to_string(userId) + "/currency",
					base + "my/balance"
				};
				for (size_t u = 0; u < 5 && gB16Robux < 0; ++u)
				{
					try
					{
						Http bh(urls[u]);
						std::string bb;
						bh.get(bb);
						StandardOut::singleton()->printf(MESSAGE_INFO, "[balance] %s -> %.120s", urls[u].c_str(), bb.c_str());
						boost::shared_ptr<const Reflection::ValueTable> bt = rbx::make_shared<const Reflection::ValueTable>();
						WebParser::parseJSONTable(bb, bt);
						auto num = [&](const char* k, int fb) -> int
						{
							auto it = bt->find(k);
							if (it == bt->end()) return fb;
							if (it->second.isType<int>()) return it->second.get<int>();
							if (it->second.isType<double>()) return (int)it->second.get<double>();
							return fb;
						};
						int r = num("robux", num("Robux", num("RobuxBalance", -1)));
						if (r >= 0)
						{
							gB16Robux = r;
							gB16Tickets = num("tickets", num("Tickets", num("TicketsBalance", 0)));
						}
					}
					catch (...)
					{
						StandardOut::singleton()->printf(MESSAGE_INFO, "[balance] %s failed", urls[u].c_str());
					}
				}
			}
		}

        intro->getDataModel()->submitTask( 
            [=](...) -> void
		{
			Network::Players* localplayers = intro->getDataModel()->find<Network::Players>();
			localplayers->resetLocalPlayer();		
			localplayers->createLocalPlayer(userId);
        },
            DataModelJob::Write
        );
	}
	catch (const RBX::http_status_error& e)
	{
		dprintf("Http status Error: %d : %s\n", e.statusCode, e.what());
		return AccountAuth_HttpErrorDetected;
	}
	catch (Platform::COMException ^e)
	{
		if (e->HResult == 0x87DD0021) {
			dprintf("FAILED UserAuth COMException: [0x%x] (%S): endpoint does not need authToken...\n", e->HResult, e->Message->Data());		
		}else if( e->HResult == 0x8015dc12){
			dprintf("FAILED UserAuth COMException: [0x%x] (%S): Check that you are using the correct SandBoxID...\n", e->HResult, e->Message->Data());		
		}else{
			dprintf("FAILED UserAuth COMException: [0x%x] (%S)\n", e->HResult, e->Message->Data());		
		}
		return AccountAuth_HttpErrorDetected;
	}
	catch ( Platform::Exception ^e )
	{
		dprintf( "FAILED UserAuth Exception: [0x%x] (%S)\n", e->HResult, e->Message->Data());
		return AccountAuth_Error;
	} 
    catch (const std::exception& e)
    {
        dprintf("Error: %s", e.what());
        return AccountAuth_Error;
    }

	if (LiveBypassed && (!currentUser || !currentUser->IsSignedIn))
	{
		liveBypassEstablished = true;
		return AccountAuth_Success;
	}
	
	try
	{
		// Initialize xboxLiveContext on successful authentification// note this is a work around
		while(!xboxLiveContext )
		{
			dprintf("initializing xboxlivecontext\n");
			xboxLiveContext = ref new XboxLiveContext( currentUser );
		}
		// we want to use this but until Microsoft fixes the xboxLiveContext bug, we cant do much here
		/*
		plat->xboxLiveContext = ref new XboxLiveContext( plat->currentGamepadUser );
		if(plat->xboxLiveContext != nullptr){
			dprintf("xboxLiveContext was not initialized\n");				
		}
		*/

		//enableVerboseXboxErrors(xboxLiveContext);  // Uncomment this if you want to see the http results from xboxlive

		dprintf("xboxLiveContext now initialized for user %S\n", currentUser->Gamertag->Data());

		storeLocalGamerPicture(xboxLiveContext);

		sendConsumeAllRequest(false);
		setRichPresence();
        setGameProgress();

		initValidSessionPoller();

		CoCreateGuid(&playerSessionGuid);

		multiplayerManager.reset(new XboxMultiplayerManager(xboxLiveContext, playerSessionGuid, intro->getDataModel()->find<Network::Players>()->getLocalPlayer()->getUserID()));

		// let xboxlive know we have started a player session. MUST make sure guid is set first
		xbEventPlayerSessionStart();

		// handle game invite/join here
		if(!gameInviteHandle.targetUserXuid.empty())
		{
			if(gameInviteHandle.followUserId != -1)
			{
				Platform::String^ inviteRef = ref new Platform::String(s2ws(&gameInviteHandle.targetUserXuid).c_str());
				startGame3(	GameJoin_Follow, gameInviteHandle.followUserId );
			}
			else
			{
				// how...
				dprintf("failed game join.\n");
			}
			//reset after consumed
			gameInviteHandle.targetUserXuid = "";
			gameInviteHandle.followUserId = -1;
			gameInviteHandle.pmpCreator = 0;
		}

		return AccountAuth_Success;
	}
	catch(Platform::Exception ^ ex)
	{
		dprintf("Error getting signed-in user: %S 0x%x\n", ex->HResult.ToString()->Data(), ex->HResult);
	}
    return AccountAuth_Error; 
}


void XboxPlatform::initVoiceChatPoller()
{
    removeGenericDataModelJob(voiceChatPoller, [=]()->void{marshaller->processEvents();} );

    XboxLiveContext^ xblcontext = xboxLiveContext;

    voiceChatPoller = addGenericDataModelJob( "voiceChatPoller", DataModelJob::Read, game->getDataModel(), 1.0 / 10.0, 
    [=]()mutable -> void 
    {
        RBXPROFILER_SCOPE("Xbox", "VoiceChatUpdate");
        if (multiplayerManager && game)
        {
            RBX::Network::Players* players = game->getDataModel()->find<RBX::Network::Players>();

            if (players)
            {
                RBX::Network::Player* localplayer = players->getLocalPlayer();
                if (localplayer)
                    if (localplayer->getNeutral())
                        multiplayerManager->setTeamChannel(0);
                    else
                    {
                        size_t teamId = localplayer->getTeamColor().getClosestPaletteIndex();
                        RBXASSERT(teamId < 255);
                        multiplayerManager->setTeamChannel((unsigned char)teamId + 1); // +1 because 0 is for neutral 
                    }

                std::vector<RBX::Network::Player> playerVector;

                PlatformService* ps = ServiceProvider::find<PlatformService>(game->getDataModel().get());

                shared_ptr<const Instances> instances = players->getPlayers();
                for(Instances::const_iterator iter = instances->begin(); iter != instances->end(); ++iter)
                {
                    if(shared_ptr<RBX::Network::Player> player = Instance::fastSharedDynamicCast<RBX::Network::Player>(*iter))
                    {
                        RBX::VoiceChatBase::TalkingDelta talkingDelta;
                        float distance = 0;
                        if (localplayer->getSharedCharacter() && player->getSharedCharacter() && localplayer->getUserID() != player->getUserID())
                            distance = (localplayer->getSharedCharacter()->getLocation().translation - player->getSharedCharacter()->getLocation().translation).length();

                        multiplayerManager->updatePlayer(player->getUserID(), distance, &talkingDelta);

                        if (ps)
                        {
                            if (talkingDelta == VoiceChatBase::TalkingChange_Start)
                                dprintf("voice start \n");// ps->voiceChatUserTalkingStartSignal(player->getUserID());
                            else if (talkingDelta == VoiceChatBase::TalkingChange_End)
                                dprintf("voice end \n");//ps->voiceChatUserTalkingEndSignal(player->getUserID());
                        }
                    }
                }
            }
        }
    });
}

void XboxPlatform::removeVoiceChatPoller()
{
    removeGenericDataModelJob(voiceChatPoller, [=]() { marshaller->processEvents(); } );
}

int XboxPlatform::getPlatformPartyMembers(shared_ptr<Reflection::ValueArray> result)
{
	// Xbox party membership never came to UWP: XDK's PartyChat::GetPartyChatViewAsync() had no
	// successor and XSAPI exposes no Party namespace. Returning 1 is exactly what the old
	// getParty() returned when the member list came back empty ("no party"), so the script
	// binding's error path behaves as it did before.
	result->clear();
	return 1;
}

int	XboxPlatform::getInGamePlayers(shared_ptr<Reflection::ValueArray> result)
{
	result->clear();
	if(multiplayerManager)
	{
		multiplayerManager->getInGamePlayers(result);
		return 0;
	}	
	return 1;
}

// needed for teleports

std::string XboxPlatform::xBox_getGamerTag() const
{
    if( !xboxLiveContext ) return "";
    return ws2s( xboxLiveContext->User->Gamertag->Data() );
}
