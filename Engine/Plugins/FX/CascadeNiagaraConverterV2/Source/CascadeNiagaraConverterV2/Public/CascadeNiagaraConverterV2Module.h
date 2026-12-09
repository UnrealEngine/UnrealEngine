// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

class FExtender;
class FMenuBuilder;
struct FAssetData;
class UParticleSystem;

DECLARE_LOG_CATEGORY_EXTERN(LogFXConverterV2, Log, Verbose);

/** Niagara message-log topics used by the V2 converter (distinct from the original plugin's topics). */
struct FCascadeConvMessageTopics
{
	static const FName VerboseConversionEventTopicName;
	static const FName ConversionEventTopicName;
};

class FCascadeNiagaraConverterV2Module : public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface

private:
	static TSharedRef<FExtender> OnExtendContentBrowserAssetSelectionMenu(const TArray<FAssetData>& SelectedAssets);
	static void AddMenuExtenderConvertEntry(FMenuBuilder& MenuBuilder, TArray<FAssetData> SelectedAssets);
	static void ExecuteConvert(TArray<UParticleSystem*> CascadeSystems);

	/** Handle to the content-browser context-menu extender registered in StartupModule, removed in ShutdownModule. */
	FDelegateHandle ContentBrowserExtenderDelegateHandle;
};
