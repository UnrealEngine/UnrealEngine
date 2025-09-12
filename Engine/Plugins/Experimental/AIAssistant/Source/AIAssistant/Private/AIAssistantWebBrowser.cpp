// Copyright Epic Games, Inc. All Rights Reserved.
	

#include "AIAssistantWebBrowser.h"

#include "Editor.h"
#include "WebBrowserModule.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Regex.h"
#include "IWebBrowserWindow.h"
#include "Misc/AssertionMacros.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"

#include "AIAssistantLog.h"
#include "AIAssistantSubsystem.h"


using namespace UE::AIAssistant;


//
// Macros.
//


// SWebBrowser::InitialURL() does not seem to load our initial URL. Loading after the SWebBrowser is created works instead. TODO - Investigate.
#define UE_AIA_SET_INITIAL_URL_VIA_WEB_BROWSER_SLATE_ARG 0


//
// SAIAssistantWebBrowser
//


void SAIAssistantWebBrowser::Construct(const FArguments& InArgs)
{
	// Load config.
	LoadConfig();


	// We need to call this mainly to initialize CEF (Chromium Embedded Framework.)
	// NOTE - We have not enabled the WebBrowserWidget for this plugin. If we had, then this would not be necessary, and this would have been taken
	// care of for us.

	TSharedPtr<IWebBrowserWindow> WebBrowserWindow;
	{
		FCreateBrowserWindowSettings WindowSettings;
		WindowSettings.bUseTransparency = true;
		WindowSettings.BrowserFrameRate = 60;

		IWebBrowserModule& WebBrowserModule = FModuleManager::LoadModuleChecked<IWebBrowserModule>("WebBrowser");
		IWebBrowserSingleton* WebBrowserSingleton = WebBrowserModule.GetSingleton();
		WebBrowserWindow = WebBrowserSingleton->CreateBrowserWindow(WindowSettings);
	}
	
	// Web Browser.

	SAssignNew(WebBrowserWidget, SWebBrowser, /*passed to SWebBrowser ctr..*/ WebBrowserWindow)
#if UE_AIA_SET_INITIAL_URL_VIA_WEB_BROWSER_SLATE_ARG
		.InitialURL(Config.MainUrl) 
#endif
		.ShowControls(false)
		.Visibility(EVisibility::Visible)
		.OnBeforeNavigation_Lambda([this](const FString& Url, const FWebNavigationRequest& Request) -> bool
		{
			bOpenedUrlChanged = Url != LastOpenedUrl;
			LastOpenedUrl = Url;
			
			// 'Navigation' means an attempt to redirect the current browser window.
			bool bOpenInThisBrowser = CanLoadUrl(Url);
				
			// If this is a redirect and the last non-redirect page loaded is in the allow-list, allow the
			// page to load.
				
			if (!bOpenInThisBrowser && Request.bIsRedirect)
			{
				bOpenInThisBrowser = CanLoadUrl(LastOpenedNonRedirectUrl);
			}
				
			if (bOpenInThisBrowser)
			{
				if (!Request.bIsRedirect)
				{
					LastOpenedNonRedirectUrl = Url;
				}
				
				return false; // ..means don't block navigation in THIS browser
			}
			else
			{
				(void) LoadUrl(Url, true); // ..open link externally instead

				return true; // ..means block navigation in THIS browser
			}
		})
		.OnBeforePopup_Lambda([this](/*no const&*/FString Url, /*no const&*/FString Frame) -> bool
		{
			// 'Popup' means an attempt to open a new browser window.

			(void) LoadUrl(Url, true); // ..open link externally instead

			return true; // ..means block navigation in THIS browser
		})
		.OnConsoleMessage_Lambda([](const FString& Message, const FString& Source, int32 Line, EWebBrowserConsoleLogSeverity WebBrowserConsoleLogSeverity) -> void
		{
			// Logs messages from JavaScript.
								
			if (WebBrowserConsoleLogSeverity == EWebBrowserConsoleLogSeverity::Error || WebBrowserConsoleLogSeverity == EWebBrowserConsoleLogSeverity::Fatal)
			{
				UE_LOG(LogAIAssistant, Error, TEXT("JavaScript Error - '%s' @ %s:%d"), *Message, *Source, Line);
			}
			else if (WebBrowserConsoleLogSeverity == EWebBrowserConsoleLogSeverity::Warning)
			{
				UE_LOG(LogAIAssistant, Warning, TEXT("JavaScript Warning - '%s' @ %s:%d"), *Message, *Source, Line);
			}
			else
			{
				UE_LOG(LogAIAssistant, Display, TEXT("JavaScript - '%s' @ %s:%d"), *Message, *Source, Line);
			}
		})
		.OnLoadStarted_Lambda([this]() -> void
		{
			UpdateWebBrowserLoadState(EWebBrowserLoadState::LoadStarted);
		})
		.OnLoadError_Lambda([this]() -> void
		{
			UpdateWebBrowserLoadState(EWebBrowserLoadState::LoadError);
		})
		.OnLoadCompleted_Lambda([this]() -> void
		{
			// If UEFN mode changes aren't being monitored, subscribe to updates.
			if (!UefnModeSubscription.IsSet())
			{
				UefnModeSubscription.Emplace(
					[this](bool bIsUefnMode) -> void
					{
						UpdateAgentEnvironment(bIsUefnMode);
					});
			}
			// If the URL changed, try updating the agent environment mode.
			if (bOpenedUrlChanged)
			{
				UpdateAgentEnvironment(
					bAgentEnvironmentIsUefn.IsSet() ? bAgentEnvironmentIsUefn.GetValue() : false);
			}
		});
	
	
	check(!WebApi.IsSet());
	WebApi.Emplace(*this, *this);

	FInternationalization::Get().OnCultureChanged().AddSP(SharedThis(this), &SAIAssistantWebBrowser::OnCultureChanged);
	
#if !UE_AIA_SET_INITIAL_URL_VIA_WEB_BROWSER_SLATE_ARG

	// Load main URL.
	
	(void) LoadUrl(Config.MainUrl, false);
	
#endif
	
	
	// Widget tree.
	
	ChildSlot
	[
		WebBrowserWidget.ToSharedRef()
	];
}


void SAIAssistantWebBrowser::OnClosed()
{
	WebBrowserLoadState = EWebBrowserLoadState::Default;
	
	ResetExecuteWhenReady();
}


void SAIAssistantWebBrowser::UpdateWebBrowserLoadState(const EWebBrowserLoadState InWebBrowserLoadState)
{
	WebBrowserLoadState = InWebBrowserLoadState; // ..set this first

	UpdateExecuteWhenReady();
};


void SAIAssistantWebBrowser::UpdateAgentEnvironment(bool bUseUefnMode)
{
	check(WebApi.IsSet());
	bool bIsAssistantPage = LastOpenedUrl.StartsWith(Config.MainUrl);
	bool bUefnModeChanged =
		bAgentEnvironmentIsUefn.IsSet() && bAgentEnvironmentIsUefn.GetValue() != bUseUefnMode;
	if (bIsAssistantPage && (bUefnModeChanged || !bAgentEnvironmentIsUefn.IsSet()))
	{
		bAgentEnvironmentIsUefn.Emplace(bUseUefnMode);

		// Configure the agent's environment.
		FAgentEnvironment AgentEnvironment;
		AgentEnvironment.Descriptor.EnvironmentName = bUseUefnMode ? TEXT("UEFN") : TEXT("UE");
		AgentEnvironment.Descriptor.EnvironmentVersion = FEngineVersion::Current().ToString();
		WebApi->AddAgentEnvironment(AgentEnvironment).Then(
			[this, bUseUefnMode](const auto& ResultFuture) mutable -> void
			{
				const auto& Result = ResultFuture.Get();
				if (Result.HasError())
				{
					UE_LOG(LogAIAssistant, Error, TEXT("%s"), *Result.GetError());
					bAgentEnvironmentIsUefn.Reset();

					bHasAgentEnvironment = false;
					UpdateWebBrowserLoadState(EWebBrowserLoadState::LoadError);
				}
				else
				{
					WebApi->SetAgentEnvironment(Result.GetValue().Id);

					bHasAgentEnvironment = true;
					UpdateWebBrowserLoadState(EWebBrowserLoadState::LoadComplete);
				}
			});
		SAIAssistantWebBrowser::OnCultureChanged();
	}
	else
	{
		UpdateWebBrowserLoadState(EWebBrowserLoadState::LoadComplete);
	}
}


bool SAIAssistantWebBrowser::LoadUrl(const FString& Url, const bool bOpenInExternalBrowser) const
{
	if (bOpenInExternalBrowser)
	{
		FString ErrorString;
		FPlatformProcess::LaunchURL(*Url, TEXT(""), &ErrorString);
		if (!ErrorString.IsEmpty())
		{
			UE_LOG(LogAIAssistant, Error, TEXT("%hs() - Could not open URL '%s' - '%s'."), __func__, *Url, *ErrorString);

			return false;
		}
	}
	else
	{
		WebBrowserWidget->LoadURL(Url);
	}
	

	return true;
}


void SAIAssistantWebBrowser::ExecuteJavaScript(const FString& JavaScript)
{
	check(WebBrowserWidget);
	WebBrowserWidget->ExecuteJavascript(JavaScript);
}


void SAIAssistantWebBrowser::BindUObject(const FString& Name, UObject* Object, bool bIsPermanent)
{
	check(WebBrowserWidget);
	WebBrowserWidget->BindUObject(Name, Object, bIsPermanent);
}


void SAIAssistantWebBrowser::UnbindUObject(const FString& Name, UObject* Object, bool bIsPermanent)
{
	check(WebBrowserWidget);
	WebBrowserWidget->UnbindUObject(Name, Object, bIsPermanent);
}


bool SAIAssistantWebBrowser::CanLoadUrl(const FString& Url) const
{
	for (const FRegexPattern& Pattern : AllowedUrlRegexPatterns)
	{
		if (FRegexMatcher(Pattern, Url).FindNext()) return true;
	}
	return false;
}


void SAIAssistantWebBrowser::LoadConfig()
{
	Config = FAIAssistantConfig::Load();
	
	// Cache regex patterns to avoid reallocation / compilation.
	AllowedUrlRegexPatterns = Config.GetAllowedUrlRegexPatterns();
}


FWebApi& SAIAssistantWebBrowser::GetWebApi()
{
	return *WebApi;
}


bool SAIAssistantWebBrowser::HasValidAIAssistantWebState() const
{
	return (LastOpenedUrl.StartsWith(Config.MainUrl) && bHasAgentEnvironment);
}


/*virtual*/ FExecuteWhenReady::EExecuteWhenReadyState SAIAssistantWebBrowser::GetExecuteWhenReadyState() /*override*/
{
	if (WebBrowserLoadState == EWebBrowserLoadState::LoadComplete)
	{
		// We assume that the deferred functions only apply while having a valid AI Assistant web state. Executing them otherwise might result in
		// undefined behavior.
		
		if (HasValidAIAssistantWebState())
		{
			return EExecuteWhenReadyState::Execute;
		}
		else
		{
			// Keep the deferred functions, if any, for whenever we do arrive at a valid AI Assistant web state.
			// (If this becomes a problem, reject instead.)
			
			return EExecuteWhenReadyState::Wait;
		}
	}
	else if (WebBrowserLoadState == EWebBrowserLoadState::LoadError)
	{
		return EExecuteWhenReadyState::Reject;
	}

	return EExecuteWhenReadyState::Wait;
}

void SAIAssistantWebBrowser::OnCultureChanged()
{
	FString LanguageCode = FInternationalization::Get().GetCurrentLanguage()->GetName();
	WebApi->UpdateGlobalLocale(LanguageCode);
}
