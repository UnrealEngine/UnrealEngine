// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Kismet-side implementations of the UnrealEd blueprint-editor bridge (IBlueprintEditorBridge)
// and of the Engine blueprint-compilation provider (IEditorBlueprintCompilationProvider). Both are
// bound by self-registering statics when the Kismet module loads, so they are available before any
// code that can reach them runs.

#include "Kismet2/BlueprintEditorBridge.h"

#include "BlueprintActionMenuBuilder.h"
#include "BlueprintActionMenuUtils.h"
#include "BlueprintCompilationManager.h"
#include "BlueprintEditor.h"
#include "BlueprintEditorProjectSettingsCustomization.h"
#include "BlueprintEditorSettingsCustomization.h"
#include "Blueprints/BlueprintDependencies.h"
#include "CallStackViewer.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor/IEditorBlueprintCompilationProvider.h"
#include "FindInBlueprintManager.h"
#include "FindInBlueprints.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SDetailsDiff.h"

namespace UE::Private
{
	extern KISMET_API bool bRunArchetypePostLoadEarly;
}

namespace UE::Kismet::Private
{

class FBlueprintEditorBridgeImpl final : public IBlueprintEditorBridge
{
public:
	virtual void CompileSynchronously(UBlueprint* Blueprint, EBlueprintCompileOptions Options, FCompilerResultsLog* Results) override
	{
		FBlueprintCompilationManager::CompileSynchronously(FBPCompileRequest(Blueprint, Options, Results));
	}

	virtual void ReparentHierarchies(const TMap<UClass*, UClass*>& OldClassToNewClass) override
	{
		FBlueprintCompilationManager::ReparentHierarchies(OldClassToNewClass);
	}

	virtual void ReinstanceStruct(UUserDefinedStruct* Struct) override
	{
		FBlueprintCompilationManager::ReinstanceStruct(Struct);
	}

	virtual void PreloadFindInBlueprintSearchManager() override
	{
		FFindInBlueprintSearchManager::Get();
	}

	virtual void FocusGlobalFindResults() override
	{
		if (const TSharedPtr<SFindInBlueprints> Dialogue = FFindInBlueprintSearchManager::Get().GetGlobalFindResults())
		{
			Dialogue->FocusForUse(false);
		}
	}

	virtual void UpdateDisplayedCallstack(TArrayView<const FFrame* const> ScriptStack) override
	{
		CallStackViewer::UpdateDisplayedCallstack(ScriptStack);
	}

	virtual void SpawnMergeConflictsDiffWindow(const UObject* RemoteAsset, const UObject* LocalAsset, const UClass* ObjectClass, const TMap<FString, TMap<FPropertySoftPath, ETreeDiffResult>>& Conflicts, UObject* OutputObject, TFunction<void(UObject* MergedOutput)> OnWindowClosed) override
	{
		const TSharedRef<SDetailsDiff> DiffView = SDetailsDiff::CreateDiffWindow(RemoteAsset, LocalAsset, {}, {}, ObjectClass);
		DiffView->ReportMergeConflicts(Conflicts);
		DiffView->SetOutputObject(OutputObject);
		DiffView->OnWindowClosedEvent.AddLambda([OnClosed = MoveTemp(OnWindowClosed)](const TSharedRef<SDetailsDiff>& InDiffView)
		{
			OnClosed(InDiffView->GetOutputObject());
		});
	}

	virtual void MakePaletteMenu(const FBlueprintActionContext& FilterContext, UClass* FilterClass, FCategorizedGraphActionListBuilder& OutBuilder) override
	{
		FBlueprintActionMenuBuilder MenuBuilder;
		FBlueprintActionMenuUtils::MakePaletteMenu(FilterContext, FilterClass, MenuBuilder);
		OutBuilder.Append(MenuBuilder);
	}

	virtual const UK2Node* ExtractNodeTemplateFromAction(const TSharedPtr<FEdGraphSchemaAction>& PaletteAction) override
	{
		return FBlueprintActionMenuUtils::ExtractNodeTemplateFromAction(PaletteAction);
	}

	virtual void UpdateNodesUnrelatedStatesAfterGraphChange(IAssetEditorInstance* AssetEditor) override
	{
		FBlueprintEditor* BlueprintEditor = static_cast<FBlueprintEditor*>(AssetEditor);
		BlueprintEditor->UpdateNodesUnrelatedStatesAfterGraphChange();
	}

	virtual void RegisterBlueprintEditorSettingsCustomizations() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout("BlueprintEditorSettings", FOnGetDetailCustomizationInstance::CreateStatic(&FBlueprintEditorSettingsCustomization::MakeInstance));
		PropertyModule.RegisterCustomClassLayout("BlueprintEditorProjectSettings", FOnGetDetailCustomizationInstance::CreateStatic(&FBlueprintEditorProjectSettingsCustomization::MakeInstance));
	}
};

static FBlueprintEditorBridgeImpl GBlueprintEditorBridgeImpl;
static struct FBlueprintEditorBridgeRegistrar
{
	FBlueprintEditorBridgeRegistrar() { SetBlueprintEditorBridge(&GBlueprintEditorBridgeImpl); }
	~FBlueprintEditorBridgeRegistrar() { SetBlueprintEditorBridge(nullptr); }
} GBlueprintEditorBridgeRegistrar_Instance;

// ---------------------------------------------------------------------------
// Engine blueprint-compilation provider (moved here from UnrealEdEditorProviders.cpp so it is
// bound exactly when the Kismet statics it forwards to become available)
// ---------------------------------------------------------------------------
class FEditorBlueprintCompilationProviderImpl final : public IEditorBlueprintCompilationProvider
{
public:
	virtual void NotifyBlueprintLoaded(UBlueprint* Blueprint) override
	{
		FBlueprintCompilationManager::NotifyBlueprintLoaded(Blueprint);
	}
	virtual void FlushCompilationQueue(FUObjectSerializeContext* InLoadContext) override
	{
		FBlueprintCompilationManager::FlushCompilationQueue(InLoadContext);
	}
	virtual void AddOrUpdateBlueprintSearchMetadata(UBlueprint* Blueprint, bool bForceRecache, bool bClearCachedValue, bool bForceOldVersion) override
	{
		EAddOrUpdateBlueprintSearchMetadataFlags Flags = bForceRecache ? EAddOrUpdateBlueprintSearchMetadataFlags::ForceRecache : EAddOrUpdateBlueprintSearchMetadataFlags::None;
		if (bClearCachedValue)
		{
			Flags |= EAddOrUpdateBlueprintSearchMetadataFlags::ClearCachedValue;
		}
		const EFiBVersion Version = bForceOldVersion ? EFiBVersion::FIB_VER_BASE : EFiBVersion::FIB_VER_NONE;
		FFindInBlueprintSearchManager::Get().AddOrUpdateBlueprintSearchMetadata(Blueprint, Flags, Version);
	}
	virtual FString QueryBlueprintFindInBlueprintValue(UBlueprint* Blueprint, bool bRebuildSearchData) override
	{
		const FSearchData SearchData = FFindInBlueprintSearchManager::Get().QuerySingleBlueprint(Blueprint, bRebuildSearchData);
		return SearchData.IsValid() ? SearchData.Value : FString();
	}

	virtual bool IsRunArchetypePostLoadEarly() const override
	{
		return UE::Private::bRunArchetypePostLoadEarly;
	}

	virtual UE::Cook::FCookDependency RecordBlueprintCookDependencies(const UBlueprint* Blueprint) const override
	{
		return UE::Private::BlueprintDependencies::RecordCookDependencies(Blueprint);
	}
};

static FEditorBlueprintCompilationProviderImpl GBlueprintCompilationProviderImpl;
static struct FEditorBlueprintCompilationProviderRegistrar
{
	FEditorBlueprintCompilationProviderRegistrar() { ::GEditorBlueprintCompilationProvider = &GBlueprintCompilationProviderImpl; }
	~FEditorBlueprintCompilationProviderRegistrar() { ::GEditorBlueprintCompilationProvider = nullptr; }
} GBlueprintCompilationProviderRegistrar_Instance;

} // namespace UE::Kismet::Private
