// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "IUMGModule.h"
#include "UMGStyle.h"
#include "UMGPrivate.h"

#include "EntitySystem/MovieSceneEntityManager.h"

DEFINE_LOG_CATEGORY(LogUMG);

// Defined in UMGRuntimeBridge.cpp. Registers/unregisters the IUMGRuntimeBridge modular feature that
// lets the Engine module use a small slice of UMG without a circular link dependency on it.
extern void RegisterUMGRuntimeBridge();
extern void UnregisterUMGRuntimeBridge();

class FUMGModule : public IUMGModule
{
public:
	/** Constructor */
	FUMGModule()
	{
	}

	/** Called right after the module DLL has been loaded and the module object has been created */
	virtual void StartupModule() override
	{
		RegisterUMGRuntimeBridge();

#if WITH_EDITOR
		if (GIsEditor)
		{
			FUMGStyle::Initialize();
		}

		// This is done so that the compiler is available in non-cooked builds when the widget blueprint is 
		// compiled again in the running game.
		FModuleManager::Get().LoadModule(TEXT("UMGEditor"));

		if (IsEngineStartupModuleLoadingComplete())
		{
			FindLiveEditInPIEVariable();
		}
		else
		{
			FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(this, &FUMGModule::FindLiveEditInPIEVariable);
		}
#endif
	}

	/** Called before the module is unloaded, right before the module object is destroyed. */
	virtual void ShutdownModule() override
	{
#if WITH_EDITOR
		if (GIsEditor)
		{
			FUMGStyle::Shutdown();
		}

		FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
#endif

		UnregisterUMGRuntimeBridge();
	}

#if WITH_EDITOR
	void FindLiveEditInPIEVariable()
	{
		UE::UMG::Private::LiveEditInPIEVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("UMG.Editor.LiveEditInPIE"));
	}
#endif

	TArray<int32> CustomFloatPropertyIDs;
	TArray<int32> CustomTransformPropertyIDs;
};

IMPLEMENT_MODULE(FUMGModule, UMG);
