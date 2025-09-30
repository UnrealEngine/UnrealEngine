// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChangeWebBrowserUserAgent.h"
#include "Modules/ModuleManager.h"
#include "WebBrowserModule.h"

IMPLEMENT_MODULE(FChangeWebBrowserUserAgent, ChangeWebBrowserUserAgent)

void FChangeWebBrowserUserAgent::StartupModule()
{
    // Obtain reference to WebBrowser module
    IWebBrowserModule& WebBrowserModule = FModuleManager::LoadModuleChecked<IWebBrowserModule>("WebBrowser");

    // Create an empty product version for the User-Agent
    FWebBrowserInitSettings Init;
    Init.ProductVersion = TEXT("");

    // Attempt to apply this initialization setting
    const bool Applied = WebBrowserModule.CustomInitialize(Init);

    // Make sure that the initialization was applied
    ensureMsgf(Applied, TEXT("Custom WebBrowser singleton initialization not applied"));
}

void FChangeWebBrowserUserAgent::ShutdownModule()
{
}