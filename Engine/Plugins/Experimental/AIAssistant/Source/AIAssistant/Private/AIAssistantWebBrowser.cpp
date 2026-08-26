// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebBrowser.h"

#include "AIAssistantCurrentConfig.h"
#include "AIAssistantWebApplication.h"
#include "AIAssistantWebConnectionWidget.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"

#include "Async/Async.h"
#include "Async/UniqueLock.h"
#include "WebBrowserModule.h"
#include "IWebBrowserWindow.h"
#include "Misc/AssertionMacros.h"
#include "PlatformHttp.h"
#include "Framework/Application/SlateApplication.h"
#include "Async/TaskGraphInterfaces.h"

#include "AIAssistantConfig.h"
#include "AIAssistantLog.h"
#include "AIAssistantMessages.h"

using namespace UE::AIAssistant;


#define LOCTEXT_NAMESPACE "SAIAssistantWebBrowser"

class SAIAssistantWebBrowser::FJavaScriptBridge : public IWebJavaScriptDelegateBinder, public IWebJavaScriptExecutor
{
public:
	explicit FJavaScriptBridge(SAIAssistantWebBrowser& InOwner) : Owner(InOwner)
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

private:
	SAIAssistantWebBrowser& Owner;
};


// SWebBrowser::InitialURL() does not seem to load our initial URL. Loading after the SWebBrowser 
// is created works instead. TODO - Investigate.
#define UE_AIA_SET_INITIAL_URL_VIA_WEB_BROWSER_SLATE_ARG 0

namespace
{
	constexpr int32 MaximumConversationSelectionAttempts = 8;
	constexpr float InitialConversationSelectionRetryDelaySeconds = 0.25f;
	constexpr float MaximumConversationSelectionRetryDelaySeconds = 2.0f;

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
	JavaScriptBridge = MakeShared<FJavaScriptBridge>(*this);

	auto Config = CurrentConfig->Load();
	
	// Web connection widget.	
	SAssignNew(WebConnectionWidget, SAIAssistantWebConnectionWidget)
		.WhenDisconnectedMessage(
			LOCTEXT("SAIAssistantWebBrowser_NotConnected", "AI Assistant is Not Connected"))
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

	TSharedPtr<IWebBrowserWindow> WebBrowserWindow = WebBrowserModule.GetSingleton()->CreateBrowserWindow(FCreateBrowserWindowSettings());
	if (!WebBrowserWindow.IsValid())
	{
		UE_LOGF(
			LogAIAssistant, Error, 
			"Could not create WebBrowserWindow from WebBrowserModule!");
		return;
	}

	ResetPageLoadTimer();
	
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
			UE_LOGF(LogAIAssistant, Display, "Navigating to %ls", *Url);
			// 'Navigation' means an attempt to redirect the current browser window.
			bool bBlockNavigation = false;
			EnsureWebApplication();
			WithWebApplication(
				[this, &Url, &Request](
					TSharedRef<FWebApplication> WebApplication) -> void
				{
					WebApplication->OnBeforeNavigation(Url, Request);
				});
			PageLoadState = EPageLoadState::Loading;
			StartPageLoadTimer();
			return bBlockNavigation;
		})
		.OnBeforePopup_Lambda([this](/*no const&*/FString Url, /*no const&*/FString Frame) -> bool
		{
			ResetPageLoadTimer();
			UE_LOGF(LogAIAssistant, Display, "Opening %ls in external browser", *Url);
			// 'Popup' means an attempt to open a new browser window.
			LoadUrl(Url, EOpenBrowserMode::System);
			return true; // ..means block navigation in THIS browser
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
		.OnLoadError_Lambda([this]() -> void
		{
			OnPageLoadError();
		})
		.OnLoadCompleted_Lambda([this]() -> void
		{
			PageLoadState = EPageLoadState::Loaded;
			ResetPageLoadTimer();
			WithWebApplication(
				[this](TSharedRef<FWebApplication> WebApplication) -> void
				{
					WebApplication->OnPageLoadComplete();
				});
			const TWeakPtr<SAIAssistantWebBrowser> WeakThis = StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared());
			AsyncTask(ENamedThreads::GameThread, [WeakThis]() { if (const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin()) { This->TrySelectDesiredConversation(); } });

			// Set keyboard focus. This makes sure that a blinking cursor will appear in text
			// boxes that are clicked on. Without this, this isn't always the case.
			// NOTE - Make sure we run this in Game Thread, so FSlateApplication::Get() doesn't
			// assert. On Mac, the lambda we're in now will often get called from an AppKit thread.
			{
				TWeakPtr<SWebBrowser> WebBrowserWidgetWeak = WebBrowserWidget;
				AsyncTask(ENamedThreads::GameThread, [WebBrowserWidgetWeak]() -> void
					{
						// Safety checks, since we can rarely end up here during Editor shutdown.
						if (const TSharedPtr<SWebBrowser> WebBrowserWidget = WebBrowserWidgetWeak.Pin();
							WebBrowserWidget.IsValid() && FSlateApplication::IsInitialized())
						{
							FSlateApplication::Get().SetKeyboardFocus(
								WebBrowserWidget, EFocusCause::SetDirectly);
						}
					});
			}
		});
	// Widget switcher widget.
	TSharedRef<SWidget> WebBrowserSharedRef = WebBrowserWidget.ToSharedRef();
	TSharedRef<SWidget> WebConnectionSharedRef = WebConnectionWidget.ToSharedRef();
	SAssignNew(WebBrowserOrWebConnectionSwitcherWidget, SWidgetSwitcher)
		.WidgetIndex_Lambda([this, WebBrowserSharedRef, WebConnectionSharedRef]() -> int32
			{
				auto SelectedWidget =
					WebConnectionWidget->GetConnectionState() ==
						SAIAssistantWebConnectionWidget::EConnectionState::Connected
					? WebBrowserSharedRef : WebConnectionSharedRef;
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
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		ResetDesiredConversationSelectionAttempt();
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
	LoadUrl(CurrentConfig->Load()->MainUrl, EOpenBrowserMode::Embedded);
}

void SAIAssistantWebBrowser::OnPageLoadError()
{
	UE_LOGF(LogAIAssistant, Error, "Load failed");
	PageLoadState = EPageLoadState::Error;
	if (WebConnectionWidget.IsValid())
	{
		UE_LOGF(LogAIAssistant, Display, "Disconnect web connection widget");
		WebConnectionWidget->Disconnect();
		WebConnectionWidget->StartReconnecting();
	}
	StopPageLoadTimer();
	EnsureWebApplication();
	WithWebApplication(
		[this](TSharedRef<FWebApplication> WebApplication) -> void
		{
			UE_LOGF(LogAIAssistant, Display, "Attempting to reset");
			WebApplication->OnPageLoadError();
		});
}

void SAIAssistantWebBrowser::InitializeWebApplication()
{
	UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
	if (!CurrentConfig->IsExiting())
	{
		ResetDesiredConversationSelectionAttempt();
		MaybeWebApplication = CreateWebApplication();
		if (MaybeWebApplication.IsValid())
		{
			MaybeWebApplication->OnConversationUpdated.AddSP(this, &SAIAssistantWebBrowser::HandleConversationUpdated);
		}
	}
}

void SAIAssistantWebBrowser::HandleConversationUpdated(FWebApplication&, const FConversationUpdateEvent& Event)
{
	OnConversationUpdated.Broadcast(Event);
}

TSharedPtr<FWebApplication> SAIAssistantWebBrowser::CreateWebApplication()
{
	auto Config = CurrentConfig->GetOrLoad();
	FString DevOptionsRawJson = Config.IsValid() ? Config->DevOptionsRawJson : FString();
	return FWebApplication::Create(
		FWebApplication::CreateWebApiFactory(*JavaScriptBridge, *JavaScriptBridge, CurrentConfig->OnPreExit()),
		DevOptionsRawJson,
		HostServices);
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
	bool bIsExiting = CurrentConfig->IsExiting();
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
	if (!HostServices.GetDroppedAssets)
	{
		return FReply::Unhandled();
	}
	return HostServices.GetDroppedAssets(DragDropEvent).IsSet() ? FReply::Handled() : FReply::Unhandled();
}

FReply SAIAssistantWebBrowser::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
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
	float LoadTimeoutInSeconds = ResetPageLoadTimer(true).NextLoadTimeoutInSeconds();
	PageLoadTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("AI assistant page load timer"),
		LoadTimeoutInSeconds,
		[this](float UnusedDeltaTime) -> bool
		{
			OnPageLoadError();
			return false;
		});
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
}

void SAIAssistantWebBrowser::TrySelectDesiredConversation()
{
	FConversationId ConversationId;
	uint64 SelectionGeneration = 0;
	{
		UE::TUniqueLock WebApplicationLock(WebApplicationMutex);
		if (!DesiredConversationId.IsSet() || bDesiredConversationSelectionPending || bDesiredConversationRetryScheduled)
		{
			return;
		}
		ConversationId = DesiredConversationId.GetValue();
		SelectionGeneration = DesiredConversationGeneration;
		bDesiredConversationSelectionPending = true;
	}
	const TWeakPtr<SAIAssistantWebBrowser> WeakThis = StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared());
	if (!RequestConversationSelection(ConversationId, [WeakThis, ConversationId, SelectionGeneration](bool bSucceeded, FString ErrorMessage) { if (const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin()) { if (This->HandleDesiredConversationSelection(SelectionGeneration, bSucceeded, ErrorMessage)) { This->NavigateToConversation(ConversationId); } } }))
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
	int32 FailureCount = 0;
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
		FailureCount = ++DesiredConversationSelectionFailureCount;
		if (FailureCount >= MaximumConversationSelectionAttempts)
		{
			FailedConversationId = DesiredConversationId;
			DesiredConversationId.Reset();
		}
		else
		{
			RetryingConversationId = DesiredConversationId;
			bDesiredConversationRetryScheduled = true;
			RetryDelay = GetConversationSelectionRetryDelay(FailureCount);
		}
	}
	if (FailedConversationId.IsSet())
	{
		UE_LOGF(LogAIAssistant, Warning, "Failed to restore conversation '%ls' after %d attempts: %ls", *FailedConversationId->Id, FailureCount, *ErrorMessage);
		OnConversationSelectionFailed.Broadcast(FailedConversationId.GetValue(), ErrorMessage);
		return false;
	}
	UE_LOGF(LogAIAssistant, Verbose, "Failed to restore conversation '%ls' on attempt %d of %d: %ls. Retrying in %.2f seconds", *RetryingConversationId->Id, FailureCount, MaximumConversationSelectionAttempts, *ErrorMessage, RetryDelay);
	const TWeakPtr<SAIAssistantWebBrowser> WeakThis = StaticCastSharedRef<SAIAssistantWebBrowser>(AsShared());
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, SelectionGeneration](float) { const TSharedPtr<SAIAssistantWebBrowser> This = WeakThis.Pin(); if (!This.IsValid()) { return false; } { UE::TUniqueLock WebApplicationLock(This->WebApplicationMutex); if (SelectionGeneration != This->DesiredConversationGeneration) { return false; } This->bDesiredConversationRetryScheduled = false; } This->TrySelectDesiredConversation(); return false; }), RetryDelay);
	return false;
}

void SAIAssistantWebBrowser::NavigateToConversation(const FConversationId& ConversationId)
{
	JavaScriptBridge->ExecuteJavaScript(FString::Printf(TEXT(R"js((() => { const basePath = window.location.pathname.replace(/\/conversations\/[^/]+\/?$/, '').replace(/\/$/, ''); window.history.pushState({}, '', `${basePath}/conversations/%s`); window.dispatchEvent(new PopStateEvent('popstate')); })();)js"), *GetConversationRouteSegment(ConversationId)));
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

SAIAssistantWebBrowser::EConnectionState SAIAssistantWebBrowser::GetConnectionState() const
{
	EConnectionState ConnectionState = EConnectionState::Reconnecting;
	switch (PageLoadState)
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
			case FWebApplication::ELoadState::NotLoaded:
				// Report the page load state.
				break;
			case FWebApplication::ELoadState::Error:
				ConnectionState = EConnectionState::Disconnected;
				break;
			case FWebApplication::ELoadState::Complete:
				ConnectionState = EConnectionState::Connected;
				break;
			}
		},
		false);
	return ConnectionState;
}

#undef LOCTEXT_NAMESPACE
