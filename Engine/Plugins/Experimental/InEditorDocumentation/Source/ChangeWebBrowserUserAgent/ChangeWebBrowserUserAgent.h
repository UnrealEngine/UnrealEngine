// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

/**
* Module to change the Initialization settings for the Web Browser module.
* Must load before the WebBrowser module singleton is created.
* Resets the product version in the browser User-Agent Http request field.
*/
class FChangeWebBrowserUserAgent final : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;
};