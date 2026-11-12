// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebBrowserNativeProxyModule.h"
#include "WebBrowserModule.h"
#include "IWebBrowserWindow.h"
#include "Misc/App.h"

class FWebBrowserNativeProxyModule : public IWebBrowserNativeProxyModule
{
public:
	virtual void StartupModule() override
	{
	}

	virtual void ShutdownModule() override
	{
		Browser.Reset();
	}

	virtual TSharedPtr<IWebBrowserWindow> GetBrowser(bool bCreate) override
	{
		if (bCreate && FApp::CanEverRender())
		{
			CreateBrowser();
		}
		return Browser;
	}

	virtual FOnBrowserAvailableEvent& OnBrowserAvailable() override
	{
		return BrowserAvailableEvent;
	}
	
private:

	void CreateBrowser()
	{
		if (!Browser.IsValid())
		{
			IWebBrowserModule& WebBrowserModule = IWebBrowserModule::Get();
			if (!WebBrowserModule.IsWebModuleAvailable())
			{
				return;
			}

#if BUILD_EMBEDDED_APP
			Browser = WebBrowserModule.GetSingleton()->CreateNativeBrowserProxy();
#else

			FCreateBrowserWindowSettings WindowSettings;
			WindowSettings.bUseTransparency = true;
			WindowSettings.bInterceptLoadRequests = true;
			WindowSettings.bShowErrorMessage = false;
			Browser = WebBrowserModule.GetSingleton()->CreateBrowserWindow(WindowSettings);
#endif
			if (!Browser.IsValid())
			{
				return;
			}

			OnBrowserAvailable().Broadcast(Browser.ToSharedRef());
		}
	}

	TSharedPtr<IWebBrowserWindow> Browser;
	FOnBrowserAvailableEvent BrowserAvailableEvent;
};


IMPLEMENT_MODULE(FWebBrowserNativeProxyModule, WebBrowserNativeProxy);
