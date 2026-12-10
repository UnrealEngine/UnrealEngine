// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "KismetCompiler.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyInterface/PropertyInterface.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceEditorStyle.h"
#include "PropertyEditorModule.h"
#include "VerseAssetCompileToolbar.h"
#include "VerseAssetCustomization.h"
#include "VerseMaterialLikeCustomization.h"
#include "VerseLogging.h"


class FPropertyInterfaceBlueprintCompilerContext : public FKismetCompilerContext
{
public:
	FPropertyInterfaceBlueprintCompilerContext(UBlueprint* SourceSketch, FCompilerResultsLog& InMessageLog, const FKismetCompilerOptions& InCompilerOptions)
		: FKismetCompilerContext(SourceSketch, InMessageLog, InCompilerOptions)
	{
	}

	virtual void SpawnNewClass(const FString& NewClassName) override
	{
		NewClass = FindObject<UPropertyInterfaceGeneratedClass>(Blueprint->GetOutermost(), *NewClassName);
		if (NewClass == nullptr)
		{
			NewClass = NewObject<UPropertyInterfaceGeneratedClass>(Blueprint->GetOutermost(), FName(*NewClassName), RF_Public | RF_Transactional);
		}
		else
		{
			// Already existed, but wasn't linked in the Blueprint yet due to load ordering issues
			FBlueprintCompileReinstancer::Create(NewClass);
		}
	}
};

namespace UE::VerseAssetsEditor::Private
{
	static bool bLegacyVerseAssetCustomizationsAllowed = false;
	static bool bLegacyVerseAssetCustomizationsRegistered = false;
	static bool bUseNewVerseAssetPicker = true;

	// Registers or unregisters the legacy Verse asset customizations to match the cvar, then rebuilds open details panels.
	static void SyncLegacyVerseAssetCustomizations()
	{
		const bool bShouldRegister = bLegacyVerseAssetCustomizationsAllowed && !bUseNewVerseAssetPicker;
		if (bShouldRegister == bLegacyVerseAssetCustomizationsRegistered)
		{
			return;
		}

		FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
		if (!PropertyEditorModule)
		{
			return;
		}

		if (bShouldRegister)
		{
			PropertyEditorModule->RegisterCustomPropertyTypeLayout(FName("Assets_material"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseMaterialLikeCustomization::MakeInstance));
			PropertyEditorModule->RegisterCustomPropertyTypeLayout(FName("Assets_texture"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseMaterialLikeCustomization::MakeInstance));
			PropertyEditorModule->RegisterCustomPropertyTypeLayout(FName("Assets_asset"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseAssetCustomization::MakeInstance));
		}
		else
		{
			PropertyEditorModule->UnregisterCustomPropertyTypeLayout(FName("Assets_material"));
			PropertyEditorModule->UnregisterCustomPropertyTypeLayout(FName("Assets_texture"));
			PropertyEditorModule->UnregisterCustomPropertyTypeLayout(FName("Assets_asset"));
		}
		bLegacyVerseAssetCustomizationsRegistered = bShouldRegister;

		if (!IsEngineExitRequested())
		{
			PropertyEditorModule->NotifyCustomizationModuleChanged();
		}
	}

	static FAutoConsoleVariableRef CVarUseNewVerseAssetPicker(
		TEXT("Verse.UI.UseNewVerseAssetPicker"),
		bUseNewVerseAssetPicker,
		TEXT("Use the TEDS Verse asset property widget for Verse asset properties (requires TEDS.UI.PropertyEditorOverride). When disabled, the legacy details customizations handle them."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			SyncLegacyVerseAssetCustomizations();
		}));
}

class FVerseAssetsEditorModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FVerseAssetsEditorModule::StartupModule()
{
	VERSE_LOGF(Verbose, "VerseAssetsEditor: StartupModule");

	FPropertyInterfaceEditorStyle::Get();

	if (GIsEditor && !IsRunningCommandlet())
	{
		FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		UE::VerseAssetsEditor::Private::bLegacyVerseAssetCustomizationsAllowed = true;
		UE::VerseAssetsEditor::Private::SyncLegacyVerseAssetCustomizations();

		FVerseCompileToolbar::Register();
	}

	auto GetCompiler = [](UBlueprint* BP, FCompilerResultsLog& InMessageLog, const FKismetCompilerOptions& InCompileOptions) -> TSharedPtr<FKismetCompilerContext>
		{
			return MakeShared<FPropertyInterfaceBlueprintCompilerContext>(BP, InMessageLog, InCompileOptions);
		};

	FKismetCompilerContext::RegisterCompilerForBP(UPropertyInterfaceBlueprint::StaticClass(), GetCompiler);
}

void FVerseAssetsEditorModule::ShutdownModule()
{
	VERSE_LOGF(Verbose, "VerseAssetsEditor: ShutdownModule");

	FVerseCompileToolbar::Unregister();

	UE::VerseAssetsEditor::Private::bLegacyVerseAssetCustomizationsAllowed = false;
	UE::VerseAssetsEditor::Private::SyncLegacyVerseAssetCustomizations();
}

IMPLEMENT_MODULE(FVerseAssetsEditorModule, VerseAssetsEditor)
