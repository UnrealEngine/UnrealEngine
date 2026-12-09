// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantWebBrowser.h"

#include "AIAssistantAgentProcessDelegate.h"
#include "AIAssistantConversationNotifications.h"
#include "AIAssistantCurrentConfig.h"
#include "AIAssistantWebApplication.h"
#include "AIAssistantWebConnectionWidget.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"

#include "Async/Async.h"
#include "Misc/EngineBuildSettings.h"
#include "Async/UniqueLock.h"
#include "Input/DragAndDrop.h"
#include "Misc/Paths.h"
#include "WebBrowserModule.h"
#include "IWebBrowserWindow.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"
#include "PlatformHttp.h"
#include "Framework/Application/SlateApplication.h"
#include "Async/TaskGraphInterfaces.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "AIAssistantConfig.h"
#include "AIAssistantExternalAgentMode.h"
#include "AIAssistantHostAccessToken.h"
#include "AIAssistantHostAccessTokenUrl.h"
#include "AIAssistantHostSignIn.h"
#include "AIAssistantLog.h"
#include "AIAssistantMessages.h"

using namespace UE::AIAssistant;


#define LOCTEXT_NAMESPACE "SAIAssistantWebBrowser"

namespace
{
	// Returns whether the file extension matches an image type supported by the page.
	// Chromium maps these extensions to the PNG, JPEG, and WebP MIME types that the page accepts.
	bool IsDroppedFileAttachedByPage(const FString& FilePath)
	{
		const FString Extension = FPaths::GetExtension(FilePath);
		for (const TCHAR* ImageExtension : { TEXT("png"), TEXT("jpg"), TEXT("jpeg"), TEXT("jpe"), TEXT("jfif"), TEXT("pjpeg"), TEXT("pjp"), TEXT("webp") })
		{
			if (Extension.Equals(ImageExtension, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	// Returns the external drag's file paths that OnDrop sends through the web API.
	TArray<FString> GetDroppedFilePaths(const FDragDropEvent& DragDropEvent)
	{
		const TSharedPtr<FExternalDragOperation> Operation = DragDropEvent.GetOperationAs<FExternalDragOperation>();
		if (!Operation.IsValid() || !Operation->HasFiles())
		{
			return TArray<FString>();
		}
		return Operation->GetFiles().FilterByPredicate([](const FString& FilePath) { return !IsDroppedFileAttachedByPage(FilePath); });
	}
}

class SAIAssistantWebBrowser::FJavaScriptBridge : public IWebJavaScriptDelegateBinder, public IWebJavaScriptExecutor
{
public:
	explicit FJavaScriptBridge(SAIAssistantWebBrowser& InOwner) :
		Owner(InOwner),
		AgentProcessDelegateOwner(
			*this,
			[&InOwner]() -> bool
			{
				// Construct creates this bridge before the browser widget, and no page can call
				// before the widget exists.
				if (!InOwner.WebBrowserWidget.IsValid())
				{
					return false;
				}
				// The CEF window's GetUrl() returns the main-frame URL that CEF last reported
				// through OnAddressChange, which it does when a navigation commits, including one
				// that ended in a redirect, so it names the page whose scripts are calling. The
				// commit and the page call reach the editor through different CEF messages. This
				// relies on Chromium committing a navigation before the new document's scripts run.
				return InOwner.IsAgentProcessBridgePage(InOwner.WebBrowserWidget->GetUrl());
			},
			InOwner.CurrentConfig->OnPreExit())
	{
	}

	void ExecuteJavaScript(const FString& JavaScript) override
	{
		check(Owner.WebBrowserWidget);
		Owner.WebBrowserWidget->ExecuteJavascript(JavaScript);
	}

	void BindUObject(const FString& Name, UObject* Object, bool bIsPermanent) override
	{
		check(Owner.WebBrowserWidget);
		Owner.WebBrowserWidget->BindUObject(Name, Object, bIsPermanent);
	}

	void UnbindUObject(const FString& Name, UObject* Object, bool bIsPermanent) override
	{
		check(Owner.WebBrowserWidget);
		Owner.WebBrowserWidget->UnbindUObject(Name, Object, bIsPermanent);
	}

	FAgentProcessDelegateOwner& GetAgentProcessDelegateOwner()
	{
		return AgentProcessDelegateOwner;
	}

private:
	SAIAssistantWebBrowser& Owner;
	// One page object serves every agent host of this browser window. Its binding is permanent and
	// cannot be taken off a loaded page, so it lives as long as this bridge. The browser widget
	// outlives the bridge, so the unbind on destruction still reaches it.
	FAgentProcessDelegateOwner AgentProcessDelegateOwner;
};


// SWebBrowser::InitialURL() does not seem to load our initial URL. Loading after the SWebBrowser 
// is created works instead. TODO - Investigate.
#define UE_AIA_SET_INITIAL_URL_VIA_WEB_BROWSER_SLATE_ARG 0

namespace
{
	constexpr int32 MaximumConversationSelectionAttempts = 8;
	constexpr float InitialConversationSelectionRetryDelaySeconds = 0.25f;
	constexpr float MaximumConversationSelectionRetryDelaySeconds = 2.0f;

	// Chromium network errors for an address the panel cannot load: an invalid URL, a scheme it does not load, a
	// redirect loop, an invalid or unsafe redirect, an unsafe port, or a request that the browser blocks.
	bool IsUnloadableAddressError(int32 LoadError)
	{
		for (const int32 Error : {-300, -301, -302, -303, -310, -311, -312, -20})
		{
			if (LoadError == Error)
			{
				return true;
			}
		}
		return false;
	}

	// Chromium's certificate errors, and the two outside their range: an invalid proxy certificate and a malformed server
	// certificate.
	bool IsCertificateError(int32 LoadError)
	{
		return (LoadError <= -200 && LoadError > -300) || LoadError == -136 || LoadError == -167;
	}

	// Certificate errors and addresses that the panel cannot load fail the same way again. Other errors, such as a lost
	// connection, can pass.
	bool IsRetryableLoadError(int32 LoadError)
	{
		return !IsCertificateError(LoadError) && !IsUnloadableAddressError(LoadError);
	}

	FString DescribeLoadError(int32 LoadError)
	{
		if (IsCertificateError(LoadError))
		{
			return FString::Printf(TEXT("The page failed to load because of a certificate error (network error %d)."), LoadError);
		}
		if (IsUnloadableAddressError(LoadError))
		{
			return FString::Printf(TEXT("The page failed to load because main_url, or a redirect from it, is an address the panel cannot load (network error %d)."), LoadError);
		}
		return FString::Printf(TEXT("The page failed to load (network error %d)."), LoadError);
	}

	// While the user has to sign in, the page rejects a selection with a JSON object whose code is sign_in_required.
	bool IsSignInRequiredError(const FString& ErrorMessage)
	{
		TSharedPtr<FJsonObject> Error;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ErrorMessage);
		FString Code;
		return FJsonSerializer::Deserialize(Reader, Error) && Error.IsValid() && Error->TryGetStringField(TEXT("code"), Code) && Code == TEXT("sign_in_required");
	}

}

float SAIAssistantWebBrowser::GetConversationSelectionRetryDelay(int32 ConsecutiveFailures)
{
	const int32 Shift = FMath::Clamp(ConsecutiveFailures - 1, 0, 20);
	return FMath::Min(InitialConversationSelectionRetryDelaySeconds * static_cast<float>(1u << Shift), MaximumConversationSelectionRetryDelaySeconds);
}


void SAIAssistantWebBrowser::Construct(const FArguments& InArgs)
{
	verify(InArgs._CurrentConfig.IsValid());  // Configuration must be set.
	CurrentConfig = InArgs._CurrentConfig;
	HostServices = InArgs._HostServices;
	ConversationNotifications = InArgs._ConversationNotifications;
	JavaScriptBridge = MakeShared<FJavaScriptBridge>(*this);

	if (ConversationNotifications.IsValid() && FSlateApplication::IsInitialized())
	{
		// The frontend counts a finished response as unseen while the editor is not the active
		// application, so it is told when that changes.
		ApplicationActivationChangedHandle =
			FSlateApplication::Get().OnApplicationActivationStateChanged().AddSP(
				this, &SAIAssistantWebBrowser::HandleApplicationActivationChanged);
	}

	auto Config = CurrentConfig->Load();
	
	// Web connection widget.	
	SAssignNew(WebConnectionWidget, SAIAssistantWebConnectionWidget)
		.OnRequestConnectionState([this]() -> SAIAssistantWebConnectionWidget::EConnectionState
			{
				switch (GetConnectionState())
				{
				case EConnectionState::Connected:
					return SAIAssistantWebConnectionWidget::EConnectionState::Connected;
				case EConnectionState::Disconnected:
					return SAIAssistantWebConnectionWidget::EConnectionState::Disconnected;
				case EConnectionState::Reconnecting:
					return SAIAssistantWebConnectionWidget::EConnectionState::Reconnecting;
				}
				checkNoEntry();
				return SAIAssistantWebConnectionWidget::EConnectionState::Disconnected;
			})
		.OnReconnect_Lambda([this]() -> void
			{
				OnReconnectStarting();
				if (WebBrowserWidget.IsValid())
				{
					UE_LOGF(LogAIAssistant, Display, "Reconnecting...");
					// Must reload to (1) clear any error page, (2) make sure the correct page is
					// actually loaded.
					InitializeWebApplication();
					LoadMainUrl();
				}
				else
				{
					UE_LOGF(
						LogAIAssistant, Error,
						"Failed to reconnect, web browser widget is not available!");
				}
			});


	// We need to do this mainly to initialize CEF (Chromium Embedded Framework.)
	// NOTE - We have not enabled the WebBrowserWidget for this plugin. If we had, then this would
	// not be necessary, and this would have been taken care of for us.
	IWebBrowserModule& WebBrowserModule = IWebBrowserModule::Get();
	if (!IWebBrowserModule::IsAvailable() || !WebBrowserModule.IsWebModuleAvailable())
	{
		UE_LOGF(
			LogAIAssistant, Error,
			"WebBrowserModule is not available! Can't create WebBrowserWindow");
		return;
	}

	TSharedPtr<IWebBrowserWindow> WebBrowserWindow = WebBrowserModule.GetSingleton()->CreateBrowserWindow(MakeWebBrowserWindowSettings());
	if (!WebBrowserWindow.IsValid())
	{
		UE_LOGF(
			LogAIAssistant, Error, 
			"Could not create WebBrowserWindow from WebBrowserModule!");
		return;
	}

	ResetPageLoadTimer();

	WebBrowserWindow->OnBeforeResourceLoad().BindSP(this, &SAIAssistantWebBrowser::HandleBeforeResourceLoad);

	// Web Browser.
	SAssignNew(WebBrowserWidget, SWebBrowser, /*passed to SWebBrowser ctr..*/ WebBrowserWindow)
#if UE_AIA_SET_INITIAL_URL_VIA_WEB_BROWSER_SLATE_ARG
		.InitialURL(Config->MainUrl) 
#endif
		.ShowControls(false)
		.ShowErrorMessage(false) // ..suppress showing error pages
		.Visibility(EVisibility::Visible)
		.OnBeforeNavigation_Lambda(
			[this](const FString& Url, const FWebNavigationRequest& Request) -> bool
		{
			return HandleBeforeNavigation(Url, Request);
		})
		.OnBeforePopup_Lambda([this](/*no const&*/FString Url, /*no const&*/FString Frame) -> bool
		{
			return HandleBeforePopup(Url);
		})
		.OnConsoleMessage_Lambda([](
			const FString& Message, const FString& Source, int32 Line,
			EWebBrowserConsoleLogSeverity WebBrowserConsoleLogSeverity) -> void
		{
			// Receives messages from JavaScript.
			switch (WebBrowserConsoleLogSeverity)
			{
			case EWebBrowserConsoleLogSeverity::Error:
				// fall through.
			case EWebBrowserConsoleLogSeverity::Fatal:
				UE_LOGF(LogAIAssistant, Display, "JavaScript Error: '%ls' @ %ls:%d",
					*Message, *Source, Line);
				break;
			case EWebBrowserConsoleLogSeverity::Warning:
				UE_LOGF(LogAIAssistant, Display, "JavaScript Warning: '%ls' @ %ls:%d",
					*Message, *Source, Line);
				break;
			default:
				UE_LOGF(LogAIAssistant, Display, "JavaScript: '%ls' @ %ls:%d",
					*Message, *Source, Line);
				break;
			}
		})
		.OnLoadError_Lambda([WeakThis = TWeakPtr<SAIAssistantWebBrowser>(StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared())), WeakWebBrowserWindow = TWeakPtr<IWebBrowserWindow>(WebBrowserWindow)]() -> void
		{
			// OnPageLoadError reconnects, which can broadcast OnWebApplicationReplaced, so it runs on the game thread.
			if (IsInGameThread())
			{
				if (const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin())
				{
					if (const TSharedPtr<IWebBrowserWindow> BrowserWindow = WeakWebBrowserWindow.Pin())
					{
						This->HandlePageLoadError(BrowserWindow->GetDocumentLoadingState(), BrowserWindow->GetLoadError());
					}
				}
				return;
			}
			AsyncTask(ENamedThreads::GameThread, [WeakThis, WeakWebBrowserWindow]()
			{
				if (const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin())
				{
					if (const TSharedPtr<IWebBrowserWindow> BrowserWindow = WeakWebBrowserWindow.Pin())
					{
						This->HandlePageLoadError(BrowserWindow->GetDocumentLoadingState(), BrowserWindow->GetLoadError());
					}
				}
			});
		})
		.OnLoadCompleted_Lambda([WeakThis = TWeakPtr<SAIAssistantWebBrowser>(StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared())), WeakWebBrowserWindow = TWeakPtr<IWebBrowserWindow>(WebBrowserWindow)]() -> void
		{
			auto CompleteLoad = [WeakThis, WeakWebBrowserWindow]()
			{
				const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin();
				const TSharedPtr<IWebBrowserWindow> BrowserWindow = WeakWebBrowserWindow.Pin();
				if (!This.IsValid() || !BrowserWindow.IsValid())
				{
					return;
				}
				This->HandlePageLoadCompleted(BrowserWindow->GetDocumentLoadingState(), BrowserWindow->GetUrl());
			};
			if (IsInGameThread())
			{
				CompleteLoad();
			}
			else
			{
				AsyncTask(ENamedThreads::GameThread, MoveTemp(CompleteLoad));
			}
		});
	// Widget switcher widget.
	TSharedRef<SWidget> WebBrowserSharedRef = WebBrowserWidget.ToSharedRef();
	TSharedRef<SWidget> WebConnectionSharedRef = WebConnectionWidget.ToSharedRef();
	SAssignNew(WebBrowserOrWebConnectionSwitcherWidget, SWidgetSwitcher)
		.WidgetIndex_Lambda([this, WebBrowserSharedRef, WebConnectionSharedRef]() -> int32
			{
				auto SelectedWidget = IsShowingConnectionState() ? WebConnectionSharedRef : WebBrowserSharedRef;
				return WebBrowserOrWebConnectionSwitcherWidget->GetWidgetIndex(SelectedWidget);
			})
		+SWidgetSwitcher::Slot()
			[
				WebBrowserSharedRef
			]
		+SWidgetSwitcher::Slot()
			[
				WebConnectionSharedRef
			];
	
	// Widget tree.
	ChildSlot
		[
			WebBrowserOrWebConnectionSwitcherWidget.ToSharedRef()
		];

	
#if !UE_AIA_SET_INITIAL_URL_VIA_WEB_BROWSER_SLATE_ARG
	InitializeWebApplication();
	LoadMainUrl();
#endif
}

/*virtual*/ SAIAssistantWebBrowser::~SAIAssistantWebBrowser()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(
			ApplicationActivationChangedHandle);
	}
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		ResetDesiredConversationSelectionAttempt();
		if (MaybeWebApplication.IsValid())
		{
			MaybeWebApplication->OnConversationUpdated.Remove(ConversationUpdatedDelegateHandle);
			MaybeWebApplication->OnNotificationCounts.Remove(NotificationCountsDelegateHandle);
		}
		MaybeWebApplication.Reset();
	}
	StopPageLoadTimer();
	// In case the web connection widget was trying to reconnect, stop it from reconnecting.
	if (WebConnectionWidget.IsValid())
	{
		WebConnectionWidget->StopReconnecting(); 
	}
}

void SAIAssistantWebBrowser::LoadMainUrl()
{
	// With the bridge, load the page that the navigation policy was built for.
	const TSharedPtr<const FConfig> BridgeConfig = GetAgentProcessBridgeConfig();
	FString MainUrl = BridgeConfig.IsValid() ? BridgeConfig->MainUrl : CurrentConfig->Load()->MainUrl;

	const uint32 LoadGeneration = ++MainUrlLoadGeneration;
	if (HostServices.HostAccessToken.IsValid() && HostServices.HostSignIn.IsValid() && HostServices.HostSignIn->IsSignedIn())
	{
		// Shows the page as loading while it waits. The host answers with no token when it cannot make one, and the
		// page then loads without it.
		PageLoadState = EPageLoadState::Loading;
		HostServices.HostAccessToken->RequestToken(
			[WeakThis = TWeakPtr<SAIAssistantWebBrowser>(StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared())),
			LoadGeneration, MainUrl = MoveTemp(MainUrl)](const FString& /*AccessToken*/) -> void
			{
				const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin();
				if (This.IsValid() && This->MainUrlLoadGeneration == LoadGeneration)
				{
					This->LoadUrl(MainUrl, EOpenBrowserMode::Embedded);
				}
			});
		return;
	}
	LoadUrl(MainUrl, EOpenBrowserMode::Embedded);
}

void SAIAssistantWebBrowser::HandleBeforeResourceLoad(
	FString Url,
	FString /*ResourceType*/,
	TMap<FString, FString>& AdditionalHeaders,
	const bool /*bAllowUserCredentials*/)
{
	if (!HostServices.HostAccessToken.IsValid())
	{
		return;
	}

	// A released build sends the token only to the service's own host. Its main_url comes from a file the user can
	// change, so it is trusted only in other builds, which load the assistant from test environments.
	const TSharedPtr<const FConfig> BridgeConfig = GetAgentProcessBridgeConfig();
	const FString MainUrl = BridgeConfig.IsValid() ? BridgeConfig->MainUrl : CurrentConfig->GetOrLoad()->MainUrl;
	if (!IsHostAccessTokenUrl(Url, MainUrl, !UE_BUILD_SHIPPING))
	{
		return;
	}

	// The engine's flag allows credentials on main frame loads only, and the service's requests come from the page.
	// The engine posts this delegate from CEF's IO thread to its UI thread, which the game thread pumps.
	const FString AccessToken = HostServices.HostAccessToken->GetToken(); // -BH[threading]
	if (!AccessToken.IsEmpty())
	{
		AdditionalHeaders.Add(TEXT("Authorization"), TEXT("Bearer ") + AccessToken);
		UE_LOGF(LogAIAssistant, Verbose, "Added the host access token to a request for %ls", *Url);
	}
	else
	{
		UE_LOGF(LogAIAssistant, Verbose, "No host access token for a request for %ls", *Url);
	}
}

bool SAIAssistantWebBrowser::HandleBeforePopup(const FString& Url)
{
	const TSharedPtr<const FConfig> BridgeConfig = GetAgentProcessBridgeConfig();
	if (BridgeConfig.IsValid() &&
		GetMainFrameNavigation(*BridgeConfig, Url) == EMainFrameNavigation::Refuse)
	{
		UE_LOGF(LogAIAssistant, Display, "Refused to open %ls", *Url);
		return true;
	}
	UE_LOGF(LogAIAssistant, Display, "Opening %ls in external browser", *Url);
	// A load still waiting on its timer would reload the page when it times out, and the page
	// would open this popup again.
	if (PageLoadTickerHandle.IsValid())
	{
		bPopupOpenedDuringLoad = true;
	}
	// 'Popup' means an attempt to open a new browser window.
	OpenInSystemBrowser(Url);
	return true; // ..means block navigation in THIS browser
}

void SAIAssistantWebBrowser::OpenInSystemBrowser(const FString& Url) const
{
	LoadUrl(Url, EOpenBrowserMode::System);
}

void SAIAssistantWebBrowser::OnPageLoadError(bool bTimedOut)
{
	check(IsInGameThread());
	if (bTimedOut)
	{
		UE_LOGF(LogAIAssistant, Display, "Load timed out after %.1f seconds",
			PageLoadTimeoutSeconds);
	}
	else
	{
		UE_LOGF(LogAIAssistant, Error, "Load failed");
	}
	if (bTimedOut && bPopupOpenedDuringLoad && !PageLoadFailure.IsSet())
	{
		PageLoadFailure = FPageLoadFailure{
			FString::Printf(
				TEXT("The page opened a window in the system browser and did not report ready ")
				TEXT("within %.0f seconds. Reconnect once you have finished there."),
				PageLoadTimeoutSeconds),
			false};
	}
	const FString Detail = PageLoadFailure.IsSet() ? PageLoadFailure->Detail
		: !bTimedOut ? FString(TEXT("The page failed to load."))
		: PageLoadState.load() == EPageLoadState::Loaded
			? FString::Printf(TEXT("The page loaded, but the assistant did not report ready within %.0f seconds."), PageLoadTimeoutSeconds)
			: FString::Printf(TEXT("The page did not load within %.0f seconds."), PageLoadTimeoutSeconds);
	const bool bRetryable = !PageLoadFailure.IsSet() || PageLoadFailure->bRetryable;
	PageLoadFailure.Reset();
	// A failure that reloading does not fix, or a later one, waits for the user's reconnect.
	bWaitingForReconnect = bWaitingForReconnect || !bRetryable;
	if (WebConnectionWidget.IsValid())
	{
		// Internal builds say why, because main_url and the page's address help a developer fix it.
		WebConnectionWidget->SetDetail(FEngineBuildSettings::IsInternalBuild() ? FText::AsCultureInvariant(Detail) : FText::GetEmpty());
	}
	PageLoadState = EPageLoadState::Error;
	StopPageLoadTimer();
	// The timer stops before the reconnect, so the reconnect does not stop the timer of its own reload. The failed page's
	// web application fails before the reconnect replaces it, so the new one starts NotLoaded and is not failed with it.
	EnsureWebApplication();
	WithWebApplication(
		[this](TSharedRef<FWebApplication> WebApplication) -> void
		{
			UE_LOGF(LogAIAssistant, Display, "Attempting to reset");
			WebApplication->OnPageLoadError();
		});
	if (WebConnectionWidget.IsValid())
	{
		UE_LOGF(LogAIAssistant, Display, "Disconnect web connection widget");
		WebConnectionWidget->Disconnect();
		if (bWaitingForReconnect)
		{
			UE_LOGF(LogAIAssistant, Warning, "The assistant panel stopped reconnecting, because reloading does not fix this failure: %ls", *Detail);
		}
		else
		{
			TGuardValue<bool> ReconnectingAfterPageLoadError(bReconnectingAfterPageLoadError, true);
			WebConnectionWidget->StartReconnecting();
		}
	}
}

void SAIAssistantWebBrowser::OnReconnectStarting()
{
	if (bReconnectingAfterPageLoadError)
	{
		return;
	}
	// The Reconnect button, or a reconnect after a failed web application, starts again with the default timeout.
	bWaitingForReconnect = false;
	PageLoadTimeout.Reset();
}

bool SAIAssistantWebBrowser::HandleBeforeNavigation(const FString& Url, const FWebNavigationRequest& Request)
{
	UE_LOGF(LogAIAssistant, Display, "Navigating to %ls", *Url);
	// 'Navigation' means an attempt to redirect the current browser window.
	bool bBlockNavigation = false;
	// Initialize the bridge configuration before applying the navigation policy.
	EnsureWebApplication();
	if (Request.bIsMainFrame)
	{
		const TSharedPtr<const FConfig> BridgeConfig = GetAgentProcessBridgeConfig();
		const EMainFrameNavigation Navigation = BridgeConfig.IsValid()
			? GetMainFrameNavigation(*BridgeConfig, Url)
			: EMainFrameNavigation::Allow;
		if (Navigation != EMainFrameNavigation::Allow)
		{
			// Reject before resetting page state so the retained page keeps its agents.
			// A redirect is refused without a system browser, because each reconnect
			// would repeat it.
			if (Navigation == EMainFrameNavigation::OpenInSystemBrowser && !Request.bIsRedirect)
			{
				UE_LOGF(
					LogAIAssistant, Display,
					"Kept the assistant panel on its own pages rather than load %ls", *Url);
				LoadUrl(Url, EOpenBrowserMode::System);
			}
			else
			{
				UE_LOGF(
					LogAIAssistant, Warning,
					"Refused to load %ls in the assistant panel, which allows only pages under main_url %ls",
					*Url, *BridgeConfig->MainUrl);
				if (Request.bIsRedirect)
				{
					// Reloading main_url repeats the redirect, so the failed load waits for Reconnect.
					PageLoadFailure = FPageLoadFailure{
						FString::Printf(TEXT("main_url is %s, but the site redirected the panel to %s, which is outside main_url."), *BridgeConfig->MainUrl, *FPlatformHttp::GetUrlBase(Url)),
						false};
				}
			}
			return true; // ..means block navigation in THIS browser
		}
		// The page being replaced takes its notion of what it displays, and of what is
		// waiting on the user, with it. The web application instance is reused across a
		// navigation, so this is the only point that observes it. A sub-frame navigation
		// leaves the page in place.
		ResetNotificationsFrontendState();
	}
	WithWebApplication(
		[this, &Url, &Request](
			TSharedRef<FWebApplication> WebApplication) -> void
		{
			WebApplication->OnBeforeNavigation(Url, Request);
		});
	// A frame inside the page does not replace the page, so the page's load state and timer stay as they are.
	if (Request.bIsMainFrame)
	{
		PageLoadState = EPageLoadState::Loading;
		// A failure or a popup recorded for the replaced page does not describe the new one.
		PageLoadFailure.Reset();
		bPopupOpenedDuringLoad = false;
		StartPageLoadTimer();
		OnPageReplaced.Broadcast();
	}
	return bBlockNavigation;
}

void SAIAssistantWebBrowser::HandlePageLoadError(EWebBrowserDocumentState DocumentState, int32 LoadError)
{
	if (DocumentState != EWebBrowserDocumentState::Error || PageLoadState.load() == EPageLoadState::Error)
	{
		return;
	}
	// A failure already recorded for this load, such as a refused redirect, explains the error that follows it.
	if (LoadError != 0 && !PageLoadFailure.IsSet())
	{
		PageLoadFailure = FPageLoadFailure{DescribeLoadError(LoadError), IsRetryableLoadError(LoadError)};
	}
	OnPageLoadError();
}

void SAIAssistantWebBrowser::InitializeWebApplication()
{
	TSharedPtr<FWebApplication> NewWebApplication;
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		if (CurrentConfig->IsExiting())
		{
			return;
		}
		NewWebApplication = CreateWebApplication();
	}
	SetWebApplication(NewWebApplication);
}

void SAIAssistantWebBrowser::HandlePageLoadCompleted(EWebBrowserDocumentState DocumentState, const FString& PageUrl)
{
	check(IsInGameThread());
	if (DocumentState != EWebBrowserDocumentState::Completed)
	{
		return;
	}
	const bool bFirstLoadReport = PageLoadState != EPageLoadState::Loaded;
	PageLoadState = EPageLoadState::Loaded;
	// Validate the loaded main-frame URL before enabling the web API or agent bridge.
	// Use the same main_url as LoadMainUrl.
	const TSharedPtr<const FConfig> BridgeConfig = GetAgentProcessBridgeConfig();
	const FString MainUrl = BridgeConfig.IsValid() ? BridgeConfig->MainUrl : CurrentConfig->GetOrLoad()->MainUrl;
	const bool bIsAssistantPage = IsMainPageUrl(MainUrl, PageUrl);
	PageLoadFailure.Reset();
	if (!bIsAssistantPage)
	{
		// Reloading main_url leads to the same page. Name main_url first, because a scheme that differs is the usual
		// cause, such as an http main_url that the site redirects to https.
		const int32 MainSchemeEnd = MainUrl.Find(TEXT("://"));
		const int32 PageSchemeEnd = PageUrl.Find(TEXT("://"));
		const FString PageScheme = PageSchemeEnd != INDEX_NONE ? PageUrl.Left(PageSchemeEnd) : FString();
		const FString PageSite = FPlatformHttp::GetUrlBase(PageUrl);
		const bool bOnlySchemeDiffers = MainSchemeEnd != INDEX_NONE && !PageScheme.IsEmpty()
			&& !MainUrl.Left(MainSchemeEnd).Equals(PageScheme, ESearchCase::IgnoreCase)
			&& IsMainPageUrl(PageScheme + MainUrl.RightChop(MainSchemeEnd), PageUrl);
		PageLoadFailure = FPageLoadFailure{
			bOnlySchemeDiffers
				? FString::Printf(TEXT("main_url is %s, but the site sent the panel to %s. The editor connects only pages under main_url, including http or https, so change main_url to use %s."), *MainUrl, *PageSite, *PageScheme.ToLower())
				: FString::Printf(TEXT("main_url is %s, but the panel ended up on %s, which is outside main_url."), *MainUrl, *PageSite),
			false};
		if (bFirstLoadReport)
		{
			UE_LOGF(LogAIAssistant, Display, "The assistant panel loaded a page from %ls, which is outside main_url %ls", *FPlatformHttp::GetUrlBase(PageUrl), *MainUrl);
		}
		// If navigation did not start a load timer, start one to reconnect after the timeout.
		if (!PageLoadTickerHandle.IsValid())
		{
			StartPageLoadTimer();
		}
	}
	const bool bAllowAgentProcessBridge = IsAgentProcessBridgePage(PageUrl);
	WithWebApplication([bAllowAgentProcessBridge, bIsAssistantPage](TSharedRef<FWebApplication> WebApplication)
	{
		WebApplication->OnPageLoadComplete(bAllowAgentProcessBridge, bIsAssistantPage);
	});
	if (bFirstLoadReport)
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		bDesiredConversationWaitsForPageReplacement = false;
	}
	TrySelectDesiredConversation();
	// Set keyboard focus. This makes sure that a blinking cursor will appear in text
	// boxes that are clicked on. Without this, this isn't always the case.
	// The load callback can arrive on an AppKit thread, so its focus work runs here on the game thread.
	// Safety checks, since we can rarely end up here during Editor shutdown.
	if (WebBrowserWidget.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(WebBrowserWidget, EFocusCause::SetDirectly);
	}
}

void SAIAssistantWebBrowser::SetWebApplication(const TSharedPtr<FWebApplication>& WebApplication)
{
	bool bReplaced = false;
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		// The same instance is already bound. Binding it again would forward each of its updates twice.
		if (WebApplication.IsValid() && MaybeWebApplication == WebApplication)
		{
			return;
		}
		const bool bHadWebApplication = MaybeWebApplication.IsValid();
		bReplaced = bHadWebApplication && WebApplication.IsValid();
		checkf(!bHadWebApplication || IsInGameThread(), TEXT("A web application is replaced only on the game thread"));
		// A selection that has not finished keeps DesiredConversationId, so the next load-completed callback requests it again.
		ResetDesiredConversationSelectionAttempt();
		if (MaybeWebApplication.IsValid())
		{
			MaybeWebApplication->OnConversationUpdated.Remove(ConversationUpdatedDelegateHandle);
			MaybeWebApplication->OnNotificationCounts.Remove(NotificationCountsDelegateHandle);
		}
		ConversationUpdatedDelegateHandle.Reset();
		NotificationCountsDelegateHandle.Reset();
		MaybeWebApplication = WebApplication;
		if (MaybeWebApplication.IsValid())
		{
			ConversationUpdatedDelegateHandle = MaybeWebApplication->OnConversationUpdated.AddSP(this, &SAIAssistantWebBrowser::HandleConversationUpdated);
			NotificationCountsDelegateHandle = MaybeWebApplication->OnNotificationCounts.AddSP(this, &SAIAssistantWebBrowser::HandleNotificationCounts);
			TellCurrentHostActive();
			// A newly bound web application has reported nothing yet. Navigations reuse the
			// instance and are handled in OnBeforeNavigation instead.
			ResetNotificationsFrontendState();
		}
	}
	// After the lock is released, because a listener can select a conversation.
	if (bReplaced)
	{
		OnWebApplicationReplaced.Broadcast();
	}
}

bool SAIAssistantWebBrowser::IsCurrentWebApplication(const FWebApplication& WebApplication) const
{
	UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
	return MaybeWebApplication.Get() == &WebApplication;
}

void SAIAssistantWebBrowser::ResetNotificationsFrontendState()
{
	if (!ConversationNotifications.IsValid())
	{
		return;
	}
	if (IsInGameThread())
	{
		ConversationNotifications->Reset();
		return;
	}
	AsyncTask(
		ENamedThreads::GameThread,
		[WeakNotifications = TWeakPtr<FConversationNotifications>(ConversationNotifications)]()
		{
			if (const TSharedPtr<FConversationNotifications> Notifications = WeakNotifications.Pin())
			{
				Notifications->Reset();
			}
		});
}

void SAIAssistantWebBrowser::HandleConversationUpdated(FWebApplication& WebApplication, const FConversationUpdateEvent& Event)
{
	// A replaced instance can still report while something holds it; only the current one is forwarded.
	if (IsCurrentWebApplication(WebApplication))
	{
		OnConversationUpdated.Broadcast(Event);
	}
}

void SAIAssistantWebBrowser::HandleNotificationCounts(
	FWebApplication& WebApplication, int32 UnreadConversationCount, int32 AttentionConversationCount)
{
	if (ConversationNotifications.IsValid() && IsCurrentWebApplication(WebApplication))
	{
		ConversationNotifications->SetCounts(UnreadConversationCount, AttentionConversationCount);
	}
}

TSharedPtr<FWebApplication> SAIAssistantWebBrowser::CreateWebApplication()
{
	// Read the file again, so a reconnect picks up a changed configuration.
	const TSharedPtr<const FConfig> Config = CurrentConfig->Load();
	FString DevOptionsRawJson = Config.IsValid() ? Config->DevOptionsRawJson : FString();
	// Use the same configuration snapshot for process creation, navigation restrictions and the page URL.
	FWebHostServices ApplicationHostServices = HostServices;
	if (ApplicationHostServices.SelectAgent)
	{
		// Only the assistant's own pages may pick an agent. Any other page the panel shows could
		// otherwise move it to an external agent, whose process bridge the page would then drive.
		// The application can be created while this widget is being destroyed, and can outlive it.
		TWeakPtr<SAIAssistantWebBrowser> WeakThis;
		if (DoesSharedInstanceExist())
		{
			WeakThis = StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared());
		}
		ApplicationHostServices.SelectAgent =
			[WeakThis, SelectAgent = MoveTemp(ApplicationHostServices.SelectAgent)](const FString& AgentId)
			{
				const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin();
				if (!This.IsValid())
				{
					return;
				}
				const FString Url = This->WebBrowserWidget.IsValid() ? This->WebBrowserWidget->GetUrl() : FString();
				if (!IsAgentSelectionAllowed(This->CurrentConfig->GetOrLoad().Get(), Url))
				{
					UE_LOGF(LogAIAssistant, Warning, "Ignored an agent selection from %ls, which is outside main_url", *Url);
					return;
				}
				SelectAgent(AgentId);
			};
	}
	if (ApplicationHostServices.GetAvailableAgents)
	{
		// The list names local programs and settings, so only the assistant's own pages get it.
		TWeakPtr<SAIAssistantWebBrowser> WeakThis;
		if (DoesSharedInstanceExist())
		{
			WeakThis = StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared());
		}
		ApplicationHostServices.GetAvailableAgents =
			[WeakThis, GetAvailableAgents = MoveTemp(ApplicationHostServices.GetAvailableAgents)](
				const TOptional<FExternalAgentLaunch>& RunningAgent) -> FAvailableAgents
			{
				const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin();
				if (!This.IsValid())
				{
					return {};
				}
				const FString Url = This->WebBrowserWidget.IsValid() ? This->WebBrowserWidget->GetUrl() : FString();
				if (!IsAgentSelectionAllowed(This->CurrentConfig->GetOrLoad().Get(), Url))
				{
					return {};
				}
				return GetAvailableAgents(RunningAgent);
			};
	}
	AgentProcessBridgeConfig.Reset();
	if (Config.IsValid() && IsAgentProcessHostEnabled(*Config))
	{
		AgentProcessBridgeConfig = Config;
		ApplicationHostServices.CreateAgentProcessHost = MakeAgentProcessHostFactory(*Config);
	}
	return FWebApplication::Create(
		FWebApplication::CreateWebApiFactory(*JavaScriptBridge, *JavaScriptBridge, CurrentConfig->OnPreExit()),
		DevOptionsRawJson,
		MoveTemp(ApplicationHostServices));
}

TSharedPtr<const FConfig> SAIAssistantWebBrowser::GetAgentProcessBridgeConfig() const
{
	UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
	return AgentProcessBridgeConfig;
}

TFunction<TUniquePtr<FAgentProcessHost>()> SAIAssistantWebBrowser::MakeAgentProcessHostFactory(const FConfig& Config)
{
	return FWebApplication::CreateAgentProcessHostFactory(
		*JavaScriptBridge, JavaScriptBridge->GetAgentProcessDelegateOwner(), Config, CurrentConfig->OnPreExit(),
		HostServices.FindEditorMcpServers);
}

bool SAIAssistantWebBrowser::IsAgentProcessBridgePage(const FString& Url) const
{
	const TSharedPtr<const FConfig> BridgeConfig = GetAgentProcessBridgeConfig();
	return BridgeConfig.IsValid() && IsMainPageUrl(BridgeConfig->MainUrl, Url);
}

bool SAIAssistantWebBrowser::SwitchExternalAgentInPlace()
{
	check(IsInGameThread());
	UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
	if (!MaybeWebApplication.IsValid() || !MaybeWebApplication->SupportsAgentSelection())
	{
		return false;
	}
	// The caller has just loaded the configuration that resolves the selected agent.
	const TSharedPtr<const FConfig> Config = CurrentConfig->GetOrLoad();
	// A page outside the new main_url could never use the agent, so a new browser loads main_url instead.
	const FString Url = WebBrowserWidget.IsValid() ? WebBrowserWidget->GetUrl() : FString();
	if (Config.IsValid() && IsAgentProcessHostEnabled(*Config) && !IsMainPageUrl(Config->MainUrl, Url))
	{
		return false;
	}
	TFunction<TUniquePtr<FAgentProcessHost>()> CreateAgentProcessHost;
	AgentProcessBridgeConfig.Reset();
	if (Config.IsValid() && IsAgentProcessHostEnabled(*Config))
	{
		AgentProcessBridgeConfig = Config;
		CreateAgentProcessHost = MakeAgentProcessHostFactory(*Config);
	}
	UE_LOGF(
		LogAIAssistant, Display, "Switching the assistant panel in place to %ls",
		AgentProcessBridgeConfig.IsValid() ? *AgentProcessBridgeConfig->Agent->Command : TEXT("the assistant service"));
	const bool bBindCurrentPage = IsAgentProcessBridgePage(Url);
	// The page changes mode when it is told, so it must find the editor already switched.
	MaybeWebApplication->SwitchAgentProcessHost(AgentProcessBridgeConfig, MoveTemp(CreateAgentProcessHost), bBindCurrentPage);
	MaybeWebApplication->UpdateAvailableAgents();
	return true;
}

bool SAIAssistantWebBrowser::HasUndeliveredToolResults() const
{
	check(IsInGameThread());
	UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
	return MaybeWebApplication.IsValid() && MaybeWebApplication->HasUndeliveredToolResults();
}

void SAIAssistantWebBrowser::UpdateAvailableAgents()
{
	WithWebApplication(
		[](TSharedRef<FWebApplication> WebApplication) -> void
		{
			WebApplication->UpdateAvailableAgents();
		},
		false);
}

void SAIAssistantWebBrowser::EnsureWebApplication()
{
	UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
	if (!MaybeWebApplication) InitializeWebApplication();
}

bool SAIAssistantWebBrowser::WithWebApplication(
	TFunction<void(TSharedRef<FWebApplication>)>&& UsingWebApplication,
	bool bCheckUsingWebApplicationIsCalled) const
{
	UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
	// Construct verifies a configuration; only an unconstructed browser, as in the unit tests, has none.
	const bool bIsExiting = CurrentConfig.IsValid() && CurrentConfig->IsExiting();
	if (bIsExiting || !MaybeWebApplication.IsValid())
	{
		check(!bCheckUsingWebApplicationIsCalled || bIsExiting);
		return false;
	}
	UsingWebApplication(MaybeWebApplication.ToSharedRef());
	return true;
}

void SAIAssistantWebBrowser::LoadUrl(const FString& Url, EOpenBrowserMode Mode) const
{
	switch (Mode)
	{
		case EOpenBrowserMode::System:
		{
			FString ErrorString;
			FPlatformProcess::LaunchURL(*Url, TEXT(""), &ErrorString);
			if (!ErrorString.IsEmpty())
			{
				UE_LOGF(
					LogAIAssistant, Error, 
					"%s() - Could not open URL '%ls' - '%ls'.", __func__, *Url, *ErrorString);
			}
			break;
		}
		case EOpenBrowserMode::Embedded:
		{
			check(WebBrowserWidget);
			WebBrowserWidget->LoadURL(Url);
			break;
		}
	}
}

FCreateBrowserWindowSettings SAIAssistantWebBrowser::MakeWebBrowserWindowSettings()
{
	// Set on the window: SWebBrowserView applies ShowErrorMessage only to a window that it creates, not to one passed in.
	// With the default, FCEFWebBrowserWindow::NotifyDocumentError loads its own error HTML after a load error.
	FCreateBrowserWindowSettings WebBrowserWindowSettings;
	WebBrowserWindowSettings.bShowErrorMessage = false;
	// Bind objects, which include the agent process bridge, to the main frame only. A cross-origin frame
	// inside the page, such as embedded third-party content, then cannot reach them. A same-origin frame
	// still can, through window.parent, so the assistant's pages must not embed same-origin pages from
	// outside main_url.
	WebBrowserWindowSettings.bJSBindingsInMainFrameOnly = true;
	// Images use the page's native drop handler. OnDrop sends paths for files excluded from the native drop.
	WebBrowserWindowSettings.DraggedFileFilter = &IsDroppedFileAttachedByPage;
	return WebBrowserWindowSettings;
}

FReply SAIAssistantWebBrowser::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	return FReply::Handled();
}

FReply SAIAssistantWebBrowser::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	return FReply::Handled();
}

FReply SAIAssistantWebBrowser::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (!GetDroppedFilePaths(DragDropEvent).IsEmpty())
	{
		return FReply::Handled();
	}
	if (!HostServices.GetDroppedAssets)
	{
		return FReply::Unhandled();
	}
	return HostServices.GetDroppedAssets(DragDropEvent).IsSet() ? FReply::Handled() : FReply::Unhandled();
}

FReply SAIAssistantWebBrowser::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	const TArray<FString> FilePaths = GetDroppedFilePaths(DragDropEvent);
	if (!FilePaths.IsEmpty())
	{
		bool bDispatched = false;
		WithWebApplication([&FilePaths, &bDispatched](TSharedRef<FWebApplication> WebApplication) { bDispatched = WebApplication->DispatchFilesDropped(FilePaths); }, false);
		if (!bDispatched)
		{
			UE_LOGF(LogAIAssistant, Warning, "Discarded %d dropped file(s): the assistant web application is not ready", FilePaths.Num());
			return FReply::Unhandled();
		}
		return FReply::Handled();
	}
	if (!HostServices.GetDroppedAssets)
	{
		return FReply::Unhandled();
	}
	TOptional<TArray<FAssistantAssetRef>> Assets = HostServices.GetDroppedAssets(DragDropEvent);
	if (!Assets.IsSet() || Assets->IsEmpty())
	{
		return FReply::Unhandled();
	}
	// Do not claim the drop unless the payload reached the frontend.
	bool bDispatched = false;
	WithWebApplication([&Assets, &bDispatched](TSharedRef<FWebApplication> WebApplication) { bDispatched = WebApplication->DispatchAssetsDropped(*Assets); }, false);
	if (!bDispatched)
	{
		UE_LOGF(LogAIAssistant, Warning, "Discarded %d dropped asset(s): the assistant web application is not ready", Assets->Num());
		return FReply::Unhandled();
	}
	return FReply::Handled();
}

void SAIAssistantWebBrowser::StartPageLoadTimer()
{
	PageLoadTimeoutSeconds = ResetPageLoadTimer(true).NextLoadTimeoutInSeconds();
	PageLoadElapsedSeconds = 0.0f;
	PageLoadTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("AI assistant page load timer"),
		0.0f,
		[this](float DeltaTime) -> bool
		{
			return TickPageLoadTimer(DeltaTime);
		});
}

bool SAIAssistantWebBrowser::TickPageLoadTimer(float DeltaTime)
{
	if (PageLoadState.load() == EPageLoadState::Loaded)
	{
		FWebApplication::ELoadState ApplicationLoadState = FWebApplication::ELoadState::NotLoaded;
		WithWebApplication([&ApplicationLoadState](TSharedRef<FWebApplication> WebApplication)
		{
			ApplicationLoadState = WebApplication->GetLoadState();
		}, false);
		// A navigation that finished after the panel stopped reconnecting can still connect, and a bot check needs the
		// user, so the card gives way to either.
		if ((ApplicationLoadState == FWebApplication::ELoadState::Complete || ApplicationLoadState == FWebApplication::ELoadState::AwaitingChallenge)
			&& bWaitingForReconnect && WebConnectionWidget.IsValid())
		{
			bWaitingForReconnect = false;
			WebConnectionWidget->Connect();
		}
		if (ApplicationLoadState == FWebApplication::ELoadState::Complete)
		{
			// The reason describes a failure the panel recovered from, so a later failure does not show it.
			if (WebConnectionWidget.IsValid())
			{
				WebConnectionWidget->SetDetail(FText::GetEmpty());
			}
			ResetPageLoadTimer();
			return false;
		}
		if (ApplicationLoadState == FWebApplication::ELoadState::Error)
		{
			// A failed web application shows the connection widget's Reconnect button, so the page is not reloaded.
			StopPageLoadTimer();
			return false;
		}
		if (ApplicationLoadState == FWebApplication::ELoadState::AwaitingChallenge)
		{
			// A bot check can wait for the user, so it is not reloaded. Passing it loads the page again, which starts
			// the timer again.
			StopPageLoadTimer();
			return false;
		}
	}
	PageLoadElapsedSeconds += FMath::Min(DeltaTime, MaximumCreditedPageLoadTickSeconds);
	if (PageLoadElapsedSeconds < PageLoadTimeoutSeconds)
	{
		return true;
	}
	if (PageLoadState.load() == EPageLoadState::Loaded)
	{
		UE_LOGF(LogAIAssistant, Warning, "The page loaded, but the assistant did not report ready within %.1f seconds", PageLoadTimeoutSeconds);
	}
	OnPageLoadError(/*bTimedOut=*/true);
	return false;
}

void SAIAssistantWebBrowser::StopPageLoadTimer()
{
	if (PageLoadTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PageLoadTickerHandle);
		PageLoadTickerHandle.Reset();
	}
}

SAIAssistantWebBrowser::FLoadTimeout& SAIAssistantWebBrowser::ResetPageLoadTimer(
	bool bOnlyIfExpired)
{
	StopPageLoadTimer();
	if (!PageLoadTimeout.IsSet() || !bOnlyIfExpired ||
		PageLoadTimeout->HasUsedAllAttempts())
	{
		PageLoadTimeout.Emplace(CurrentConfig->Load()->LoadTimeoutInSeconds);
	}
	return *PageLoadTimeout;
}

void SAIAssistantWebBrowser::CreateConversation()
{
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		DesiredConversationId.Reset();
		ResetDesiredConversationSelectionAttempt();
	}
	WithWebApplication(
		[](TSharedRef<FWebApplication> WebApplication) -> void
		{
			WebApplication->CreateConversation();
		});
}

TFuture<TValueOrError<FConversation, FString>> SAIAssistantWebBrowser::GetConversation(const FConversationId& ConversationId) const
{
	TSharedRef<TPromise<TValueOrError<FConversation, FString>>> Promise = MakeShared<TPromise<TValueOrError<FConversation, FString>>>();
	TFuture<TValueOrError<FConversation, FString>> Future = Promise->GetFuture();
	const bool bCalled = WithWebApplication([Promise, ConversationId](TSharedRef<FWebApplication> WebApplication)
	{
		WebApplication->GetConversation(ConversationId).Next([Promise](TValueOrError<FConversation, FString> Result)
		{
			Promise->SetValue(MoveTemp(Result));
		});
	}, false);
	if (!bCalled)
	{
		Promise->SetValue(MakeError(FString(TEXT("AI Assistant is not available"))));
	}
	return Future;
}

bool SAIAssistantWebBrowser::IsWebApplicationFailed() const
{
	bool bWebApplicationFailed = false;
	WithWebApplication([&bWebApplicationFailed](TSharedRef<FWebApplication> WebApplication)
	{
		bWebApplicationFailed = WebApplication->GetLoadState() == FWebApplication::ELoadState::Error;
	}, false);
	return bWebApplicationFailed;
}

void SAIAssistantWebBrowser::ReconnectIfWebApplicationFailed()
{
	if (!IsWebApplicationFailed() || !WebConnectionWidget.IsValid())
	{
		return;
	}
	UE_LOGF(LogAIAssistant, Display, "The web application failed. Reconnecting web connection widget");
	// The same steps as OnPageLoadError. StartReconnecting does nothing while the widget is connected, so it is
	// disconnected first. Its reconnect handler runs before it returns.
	WebConnectionWidget->Disconnect();
	WebConnectionWidget->StartReconnecting();
}

#if WITH_DEV_AUTOMATION_TESTS
void SAIAssistantWebBrowser::SetUpWebConnectionWidget(TFunction<void()>&& OnReconnect, bool bUseReconnectingTicker)
{
	// Construct makes the connection widget that its widget switcher shows, so this is only for a browser without one.
	check(!WebConnectionWidget.IsValid());
	// The connection state binding of the widget that Construct makes, with the test's reconnect handler.
	SAssignNew(WebConnectionWidget, SAIAssistantWebConnectionWidget)
		.bUseReconnectingTicker(bUseReconnectingTicker)
		.OnRequestConnectionState([this]() -> SAIAssistantWebConnectionWidget::EConnectionState
			{
				switch (GetConnectionState())
				{
				case EConnectionState::Connected:
					return SAIAssistantWebConnectionWidget::EConnectionState::Connected;
				case EConnectionState::Disconnected:
					return SAIAssistantWebConnectionWidget::EConnectionState::Disconnected;
				case EConnectionState::Reconnecting:
					return SAIAssistantWebConnectionWidget::EConnectionState::Reconnecting;
				}
				checkNoEntry();
				return SAIAssistantWebConnectionWidget::EConnectionState::Disconnected;
			})
		.OnReconnect_Lambda([this, OnReconnect = MoveTemp(OnReconnect)]() -> void
			{
				OnReconnectStarting();
				OnReconnect();
			});
}
#endif

bool SAIAssistantWebBrowser::IsShowingConnectionState() const
{
	// A web application can fail after the page loaded, without a page load error that disconnects the connection widget.
	// The widget is shown then too, and its Reconnect button starts from the lost connection that the widget requests.
	return WebConnectionWidget.IsValid() && (WebConnectionWidget->GetConnectionState() != SAIAssistantWebConnectionWidget::EConnectionState::Connected || IsWebApplicationFailed());
}

void SAIAssistantWebBrowser::SelectConversation(const FConversationId& ConversationId)
{
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		DesiredConversationId = ConversationId;
		ResetDesiredConversationSelectionAttempt();
	}
	TrySelectDesiredConversation();
}

void SAIAssistantWebBrowser::ResetDesiredConversationSelectionAttempt()
{
	++DesiredConversationGeneration;
	DesiredConversationSelectionFailureCount = 0;
	bDesiredConversationSelectionPending = false;
	bDesiredConversationRetryScheduled = false;
	bDesiredConversationWaitsForPageReplacement = false;
}

void SAIAssistantWebBrowser::TrySelectDesiredConversation()
{
	FConversationId ConversationId;
	uint64 SelectionGeneration = 0;
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		if (!DesiredConversationId.IsSet() || bDesiredConversationSelectionPending || bDesiredConversationRetryScheduled || bDesiredConversationWaitsForPageReplacement)
		{
			return;
		}
		ConversationId = DesiredConversationId.GetValue();
		SelectionGeneration = DesiredConversationGeneration;
		bDesiredConversationSelectionPending = true;
	}
	const TWeakPtr<SAIAssistantWebBrowser> WeakThis = StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared());
	if (!RequestConversationSelection(ConversationId, [WeakThis, ConversationId, SelectionGeneration](bool bSucceeded, FString ErrorMessage) { if (const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin()) { if (This->HandleDesiredConversationSelection(SelectionGeneration, bSucceeded, ErrorMessage)) { This->NavigateToSelectedConversation(SelectionGeneration, ConversationId); } } }))
	{
		HandleDesiredConversationSelection(SelectionGeneration, false, TEXT("Web application unavailable"));
	}
}

bool SAIAssistantWebBrowser::RequestConversationSelection(const FConversationId& ConversationId, TFunction<void(bool, FString)> OnComplete)
{
	const TSharedRef<TFunction<void(bool, FString)>> SharedOnComplete = MakeShared<TFunction<void(bool, FString)>>(MoveTemp(OnComplete));
	return WithWebApplication([ConversationId, SharedOnComplete](TSharedRef<FWebApplication> WebApplication) { WebApplication->SelectConversation(ConversationId).Next([SharedOnComplete](TValueOrError<void, FString> Result) { AsyncTask(ENamedThreads::GameThread, [SharedOnComplete, bSucceeded = Result.HasValue(), ErrorMessage = Result.HasError() ? Result.GetError() : FString()]() { (*SharedOnComplete)(bSucceeded, ErrorMessage); }); }); }, false);
}

bool SAIAssistantWebBrowser::HandleDesiredConversationSelection(uint64 SelectionGeneration, bool bSucceeded, const FString& ErrorMessage)
{
	float RetryDelay = 0.0f;
	TOptional<FConversationId> FailedConversationId;
	TOptional<FConversationId> RetryingConversationId;
	TOptional<FConversationId> NeedsSignInConversationId;
	int32 FailureCount = 0;
	const bool bNeedsSignIn = !bSucceeded && IsSignInRequiredError(ErrorMessage);
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		if (SelectionGeneration != DesiredConversationGeneration)
		{
			return false;
		}
		bDesiredConversationSelectionPending = false;
		if (bSucceeded)
		{
			DesiredConversationId.Reset();
			return true;
		}
		if (bDesiredConversationRetryScheduled)
		{
			return false;
		}
		if (bNeedsSignIn)
		{
			// A retry gets the same answer while the user is signed out. A sign-in replaces the page, and
			// HandlePageLoadCompleted requests DesiredConversationId again on the first load report of the new page.
			DesiredConversationSelectionFailureCount = 0;
			bDesiredConversationWaitsForPageReplacement = true;
			NeedsSignInConversationId = DesiredConversationId;
		}
		else if (++DesiredConversationSelectionFailureCount >= MaximumConversationSelectionAttempts)
		{
			FailedConversationId = DesiredConversationId;
			DesiredConversationId.Reset();
		}
		else
		{
			RetryingConversationId = DesiredConversationId;
			bDesiredConversationRetryScheduled = true;
			RetryDelay = GetConversationSelectionRetryDelay(DesiredConversationSelectionFailureCount);
		}
		FailureCount = DesiredConversationSelectionFailureCount;
	}
	if (NeedsSignInConversationId.IsSet())
	{
		UE_LOGF(LogAIAssistant, Log, "The page asks for a sign-in before it restores conversation '%ls'", *NeedsSignInConversationId->Id);
		OnConversationSelectionNeedsSignIn.Broadcast(NeedsSignInConversationId.GetValue());
		return false;
	}
	if (FailedConversationId.IsSet())
	{
		UE_LOGF(LogAIAssistant, Warning, "Failed to restore conversation '%ls' after %d attempts: %ls", *FailedConversationId->Id, FailureCount, *ErrorMessage);
		OnConversationSelectionFailed.Broadcast(FailedConversationId.GetValue(), ErrorMessage);
		return false;
	}
	UE_LOGF(LogAIAssistant, Verbose, "Failed to restore conversation '%ls' on attempt %d of %d: %ls. Retrying in %.2f seconds", *RetryingConversationId->Id, FailureCount, MaximumConversationSelectionAttempts, *ErrorMessage, RetryDelay);
	const TWeakPtr<SAIAssistantWebBrowser> WeakThis = StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared());
	FTickerDelegate Retry = FTickerDelegate::CreateLambda([WeakThis, SelectionGeneration](float) { const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin(); if (!This.IsValid()) { return false; } { UE::TUniqueLock WebApplicationLock(This->WebApplicationMutex); if (SelectionGeneration != This->DesiredConversationGeneration) { return false; } This->bDesiredConversationRetryScheduled = false; } This->TrySelectDesiredConversation(); return false; });
#if WITH_DEV_AUTOMATION_TESTS
	ScheduleConversationSelectionRetryForTesting(MoveTemp(Retry), RetryDelay);
#else
	FTSTicker::GetCoreTicker().AddTicker(MoveTemp(Retry), RetryDelay);
#endif
	return false;
}

#if WITH_DEV_AUTOMATION_TESTS
void SAIAssistantWebBrowser::ScheduleConversationSelectionRetryForTesting(FTickerDelegate Retry, float RetryDelay)
{
	FTSTicker::GetCoreTicker().AddTicker(MoveTemp(Retry), RetryDelay);
}
#endif

void SAIAssistantWebBrowser::NavigateToSelectedConversation(uint64 SelectionGeneration, const FConversationId& ConversationId)
{
	const auto IsCurrentSelection = [this, SelectionGeneration]()
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		return SelectionGeneration == DesiredConversationGeneration;
	};
	if (!IsCurrentSelection())
	{
		return;
	}
	// The event follows the route change, so a listener never shows the page before the change is sent.
	// The page applies the change asynchronously, so this does not report that the conversation is rendered.
	NavigateToConversation(ConversationId);
	// A newer selection or a web application reset during the route change replaces this one.
	if (!IsCurrentSelection())
	{
		return;
	}
	OnConversationSelectionSucceeded.Broadcast(ConversationId);
}

void SAIAssistantWebBrowser::NavigateToConversation(const FConversationId& ConversationId)
{
	// Newer pages navigate to the conversation themselves, in lower case. Pushing it again would start a second navigation
	// and add a history entry, so the push is kept only for pages that have not navigated.
	JavaScriptBridge->ExecuteJavaScript(FString::Printf(TEXT(R"js(
(() => {
  const segment = '%s';
  const path = window.location.pathname;
  const current = path.match(/\/conversations\/([^/]+)\/?$/);
  if (current && (current[1] === segment || current[1] === segment.toLowerCase())) {
    return;
  }
  const basePath = (current ? path.slice(0, current.index) : path).replace(/\/$/, '');
  window.history.pushState({}, '', `${basePath}/conversations/${segment}`);
  window.dispatchEvent(new PopStateEvent('popstate'));
})();
)js"), *GetConversationRouteSegment(ConversationId)));
}

FString SAIAssistantWebBrowser::GetConversationRouteSegment(const FConversationId& ConversationId)
{
	return FPlatformHttp::UrlEncode(ConversationId.Id);
}

void SAIAssistantWebBrowser::AddUserMessageToConversation(
	const FString& VisiblePrompt, const FString& HiddenContext)
{
	WithWebApplication(
		[&VisiblePrompt, &HiddenContext](TSharedRef<FWebApplication> WebApplication) -> void
		{
			WebApplication->AddUserMessageToConversation(
				CreateUserMessage(VisiblePrompt, HiddenContext));
		});
}

void SAIAssistantWebBrowser::TellHostActive(bool bActive)
{
	if (!ConversationNotifications.IsValid())
	{
		return;
	}
	if (!IsInGameThread())
	{
		// A web application can first be set off the game thread.
		AsyncTask(
			ENamedThreads::GameThread,
			[WeakThis = TWeakPtr<SAIAssistantWebBrowser>(
				StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared())), bActive]()
			{
				if (const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin())
				{
					This->TellHostActive(bActive);
				}
			});
		return;
	}
	WithWebApplication(
		[bActive](TSharedRef<FWebApplication> WebApplication) -> void
		{
			WebApplication->SetHostActive(bActive);
		},
		/*bCheckUsingWebApplicationIsCalled*/ false);
}

void SAIAssistantWebBrowser::TellCurrentHostActive()
{
	if (!IsInGameThread())
	{
		// Slate is read only on the game thread. A web application can first be set off it.
		AsyncTask(
			ENamedThreads::GameThread,
			[WeakThis = TWeakPtr<SAIAssistantWebBrowser>(
				StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared()))]()
			{
				if (const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin())
				{
					This->TellCurrentHostActive();
				}
			});
		return;
	}
	TellHostActive(FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive());
}

void SAIAssistantWebBrowser::HandleApplicationActivationChanged(bool bIsActive)
{
	TellHostActive(bIsActive);
}

SAIAssistantWebBrowser::EConnectionState SAIAssistantWebBrowser::GetConnectionState() const
{
	EConnectionState ConnectionState = EConnectionState::Reconnecting;
	switch (PageLoadState.load())
	{
	case EPageLoadState::Loading:
		ConnectionState = EConnectionState::Reconnecting;
		break;
	case EPageLoadState::Loaded:
		ConnectionState = EConnectionState::Connected;
		break;
	case EPageLoadState::NotLoaded:
		[[fallthrough]];
	case EPageLoadState::Error:
		ConnectionState = EConnectionState::Disconnected;
		break;
	}
	WithWebApplication(
		[&ConnectionState](TSharedRef<FWebApplication> WebApplication) -> void
		{
			switch (WebApplication->GetLoadState())
			{
			case FWebApplication::ELoadState::AwaitingChallenge:
				// The loaded bot check shows, so the user can pass it.
				ConnectionState = EConnectionState::Connected;
				break;
			case FWebApplication::ELoadState::Error:
				ConnectionState = EConnectionState::Disconnected;
				break;
			case FWebApplication::ELoadState::Complete:
				ConnectionState = EConnectionState::Connected;
				break;
			default:
				// Still loading or not loaded: report the page load state.
				break;
			}
		},
		false);
	return ConnectionState;
}

#undef LOCTEXT_NAMESPACE
