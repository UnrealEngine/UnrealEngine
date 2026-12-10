// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Colors/VerseColor.h"
#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "IVersePrintHandler.h"
#include "VerseDiagnostic.h"
#include "VerseString.h"

class FUnrealEngineExperimentalModule : public IModuleInterface, IVersePrintHandler
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// IVersePrintHandler
	virtual void Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color) override;
	virtual void Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext) override;
	// ~IVersePrintHandler

private:

	void OnModuleChanged(FName ModuleName, EModuleChangeReason ChangeReason);

	bool bRegisteredPrintHandler = false;
};
