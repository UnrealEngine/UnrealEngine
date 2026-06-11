// Copyright Epic Games, Inc. All Rights Reserved.

#include "KismetCompiler.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyInterface/PropertyInterface.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceEditorStyle.h"
#include "PropertyEditorModule.h"
#include "VerseAssetCompileToolbar.h"
#include "VerseAssetCustomizations.h"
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

class FVerseAssetsEditorModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FVerseAssetsEditorModule::StartupModule()
{
	VERSE_LOG(Verbose, TEXT("VerseAssetsEditor: StartupModule"));

	FPropertyInterfaceEditorStyle::Get();

	if (GIsEditor && !IsRunningCommandlet())
	{
		FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor").RegisterCustomPropertyTypeLayout(FName("Assets_asset"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseAssetCustomization::MakeInstance));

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
	VERSE_LOG(Verbose, TEXT("VerseAssetsEditor: ShutdownModule"));

	FVerseCompileToolbar::Unregister();

	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		// StaticClass can fail here for verse classes
		FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor").UnregisterCustomPropertyTypeLayout(FName("Assets_asset"));
	}
}

IMPLEMENT_MODULE(FVerseAssetsEditorModule, VerseAssetsEditor)
