// Copyright Epic Games, Inc. All Rights Reserved.
#include "CommonUIFocusContextProvider.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

class FSlateDebuggerCommonUIModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		IModularFeatures::Get().RegisterModularFeature(ISlateDebuggerFocusContextProvider::GetModularFeatureName(), &FocusContextProvider);
	}

	virtual void ShutdownModule() override
	{
		IModularFeatures::Get().UnregisterModularFeature(ISlateDebuggerFocusContextProvider::GetModularFeatureName(), &FocusContextProvider);
	}

private:
	FCommonUIFocusContextProvider FocusContextProvider;
};

IMPLEMENT_MODULE(FSlateDebuggerCommonUIModule, SlateDebuggerCommonUI)
