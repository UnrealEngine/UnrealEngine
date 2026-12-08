// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeEditorPipelinesModule.h"

#include "InterchangeEditorPipelineDetails.h"
#include "InterchangeEditorPipelineStyle.h"
#include "InterchangeImportPresetAsset.h"
#include "InterchangeImportPresetCustomizations.h"
#include "InterchangeImportPresetUtilities.h"
#include "InterchangeMaterialXPipeline.h"
#include "InterchangeMaterialXPipelineCustomizations.h"
#include "InterchangeglTFPipeline.h"
#include "InterchangeGLTFPipelineCustomizations.h"
#include "InterchangePipelineBase.h"
#include "InterchangePresetProjectSettingsCustomization.h"

#include "AssetTextFilter.h"
#include "AssetTypeCategories.h"
#include "AssetToolsModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserItem.h"
#include "EditorAssetLibrary.h"
#include "Engine/Engine.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Nodes/InterchangeBaseNode.h"
#include "PropertyEditorModule.h"

#define LOCTEXT_NAMESPACE "InterchangeEditorPipelines"

namespace UE::Interchange::Private
{
	static FName GetDenyListItemOwnerName()
	{
		static const FName DenyListItemOwner("InterchangeUE");
		return DenyListItemOwner;
	}

	static void HidePresetCacheFolder(const FString& RootContentPath)
	{
		IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
		AssetTools.GetFolderPermissionList()->AddDenyListItem(GetDenyListItemOwnerName(), RootContentPath / FPresetAssetUtilities::GetPresetCacheFolderName());
	}

	// Filter on the InterchangeImportPresetAsset to search it also on the TranslatorClass on a FilePickerAsset dropdown
	class FInterchangePresetTextFilterHandler : public IAssetTextFilterHandler
	{
	public:
		virtual bool HandleTextFilterValue(const FContentBrowserItem& InContentBrowserItem,
										   const FTextFilterString& InValue,
										   const ETextFilterTextComparisonMode InTextComparisonMode,
										   bool& bOutIsMatch) override
		{
			using namespace UE::Interchange::PresetAsset;

			auto TryMatchTag = [&InContentBrowserItem, &InValue, InTextComparisonMode](const FName TagName, bool& bOutMatched) -> bool
			{
				const FContentBrowserItemDataAttributeValue AttributeValue = InContentBrowserItem.GetItemAttribute(TagName);
				if (AttributeValue.IsValid())
				{
					bOutMatched = InValue.CompareFString(AttributeValue.GetValue<FString>(), InTextComparisonMode);
					return true;
				}
				return false;
			};

			bool bMatched = false;
			if (TryMatchTag(FRegistryTags::TranslatorClassTag, bMatched))
			{
				if (bMatched)
				{
					bOutIsMatch = true;
					return true;
				}
			}

			return false;
		}

		virtual bool HandleTextFilterKeyValue(const FContentBrowserItem& InContentBrowserItem,
											  const FName& InKey,
											  const FTextFilterString& InValue,
											  const ETextFilterComparisonOperation InComparisonOperation,
											  const ETextFilterTextComparisonMode InTextComparisonMode,
											  bool& bOutIsMatch) override
		{
			return false;
		}
	};
}

class FInterchangeEditorPipelinesModule : public IInterchangeEditorPipelinesModule
{
public:
	FInterchangeEditorPipelinesModule()
		: InterchangeAssetCategory(EAssetTypeCategories::Misc)
	{
	}

private:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// Called when we start the module
	void RegisterItems();
	
	// Can be called multiple times
	void ReleaseResources();

	void OnPluginContentMounted(IPlugin& Plugin);

	TSharedRef<FPropertySection> RegisterPropertySection(FPropertyEditorModule& PropertyModule, FName ClassName, FName SectionName, FText DisplayName);
	void RegisterPropertySectionMappings();
	void UnregisterPropertySectionMappings();

	EAssetTypeCategories::Type InterchangeAssetCategory;

	/** Pointer to the style set to use for the UI. */
	TSharedPtr<ISlateStyle> InterchangeEditorPipelineStyle = nullptr;

	TMultiMap<FName, FName> RegisteredPropertySections;
	TArray<FName> PropertiesTypesToUnregisterOnShutdown;

	TArray<FName> ClassesToUnregisterOnShutdown;

	FDelegateHandle PreExitHandle;
	FDelegateHandle OnPostEngineInitHandle;
	FDelegateHandle OnScanEndedHandle;
	FDelegateHandle OnPluginContentMountedHandle;

	TUniquePtr<UE::Interchange::Private::FInterchangePresetTextFilterHandler> PresetTextFilterHandler;
};

IMPLEMENT_MODULE(FInterchangeEditorPipelinesModule, InterchangeEditorPipelines)

void FInterchangeEditorPipelinesModule::StartupModule()
{
	using namespace UE::Interchange::PresetAsset;

	if (OnPostEngineInitHandle.IsValid())
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(OnPostEngineInitHandle);
	}

	if (GEngine)
	{
		RegisterItems();
	}
	else
	{
		OnPostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FInterchangeEditorPipelinesModule::RegisterItems);
	}

	ClassesToUnregisterOnShutdown.Reset();
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	ClassesToUnregisterOnShutdown.Add(UInterchangeBaseNode::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangeBaseNodeDetailsCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(UInterchangePipelineBase::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangePipelineBaseDetailsCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(UInterchangeMaterialXPipeline::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangeMaterialXPipelineCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(UMaterialXPipelineSettings::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangeMaterialXPipelineSettingsCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(UInterchangeGLTFPipeline::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangeGLTFPipelineCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(UGLTFPipelineSettings::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangeGLTFPipelineSettingsCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(UInterchangeImportPresetAsset::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FImportPresetCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(UInterchangePresetProjectSettings::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangePresetSettingsCustomization::MakeInstance));

	if (!InterchangeEditorPipelineStyle.IsValid())
	{
		InterchangeEditorPipelineStyle = MakeShared<FInterchangeEditorPipelineStyle>();
	}

	FAssetToolsModule& AssetToolsModule = FAssetToolsModule::GetModule();
	IAssetTools& AssetTools = AssetToolsModule.Get();

	InterchangeAssetCategory = AssetTools.RegisterAdvancedAssetCategory(FName(TEXT("Interchange")), NSLOCTEXT("InterchangeEditorPipelineModule", "InterchangeAssetCategoryCategoryName", "Interchange"));

	if (!PresetTextFilterHandler.IsValid())
	{
		PresetTextFilterHandler = MakeUnique<UE::Interchange::Private::FInterchangePresetTextFilterHandler>();
		PresetTextFilterHandler->RegisterHandler();
	}

	PreExitHandle = FCoreDelegates::OnPreExit.AddLambda([this]()
		{
			ReleaseResources();
		});
}

void FInterchangeEditorPipelinesModule::ShutdownModule()
{
	// Release resources in case the module is unloaded before OnPreExit fires, i.e. test tear-down or hot-reload
	ReleaseResources();
}

void FInterchangeEditorPipelinesModule::RegisterItems()
{
	RegisterPropertySectionMappings();

	using namespace UE::Interchange;

	// In UEFN, only the open project is writable, and the project changes during the session
	FPresetAssetUtilities::SetPresetCacheRootDirResolver([]()
	{
		return TEXT("/") + UEditorAssetLibrary::GetProjectRootAssetDirectory();
	});

	// The cache folder may live under any project's root, so it is hidden under every content root
	TArray<FString> RootContentPaths;
	FPackageName::QueryRootContentPaths(RootContentPaths);
	for (const FString& RootContentPath : RootContentPaths)
	{
		Private::HidePresetCacheFolder(RootContentPath);
	}

	if (!OnPluginContentMountedHandle.IsValid())
	{
		OnPluginContentMountedHandle = IPluginManager::Get().OnNewPluginContentMounted().AddRaw(this, &FInterchangeEditorPipelinesModule::OnPluginContentMounted);
	}

	if (!OnScanEndedHandle.IsValid())
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		OnScanEndedHandle = AssetRegistryModule.Get().OnScanEnded().AddLambda([]() { PresetAsset::ConvertProjectStacksToPresets(); });
	}
}

void FInterchangeEditorPipelinesModule::OnPluginContentMounted(IPlugin& Plugin)
{
	if (Plugin.CanContainContent())
	{
		UE::Interchange::Private::HidePresetCacheFolder(Plugin.GetMountedAssetPath());
	}
}

void FInterchangeEditorPipelinesModule::ReleaseResources()
{
	if (PreExitHandle.IsValid())
	{
		FCoreDelegates::OnPreExit.Remove(PreExitHandle);
	}

	if (PresetTextFilterHandler.IsValid())
	{
		PresetTextFilterHandler->UnregisterHandler();
		PresetTextFilterHandler.Reset();
	}

	if (OnScanEndedHandle.IsValid())
	{
		if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
		{
			if (IAssetRegistry* AssetRegistry = AssetRegistryModule->TryGet())
			{
				AssetRegistry->OnScanEnded().Remove(OnScanEndedHandle);
			}
		}
	}

	if (OnPluginContentMountedHandle.IsValid())
	{
		IPluginManager::Get().OnNewPluginContentMounted().Remove(OnPluginContentMountedHandle);
		OnPluginContentMountedHandle.Reset();
	}

	UE::Interchange::FPresetAssetUtilities::SetPresetCacheRootDirResolver(nullptr);

	if(FAssetToolsModule* AssetToolsModule = FModuleManager::GetModulePtr<FAssetToolsModule>("AssetTools"))
	{
		AssetToolsModule->Get().GetFolderPermissionList()->UnregisterOwner(UE::Interchange::Private::GetDenyListItemOwnerName());
	}

	FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
	if (PropertyEditorModule)
	{
		for (FName ClassName : ClassesToUnregisterOnShutdown)
		{
			PropertyEditorModule->UnregisterCustomClassLayout(ClassName);
		}

		for (FName PropertyName : PropertiesTypesToUnregisterOnShutdown)
		{
			PropertyEditorModule->UnregisterCustomPropertyTypeLayout(PropertyName);
		}
	}
	ClassesToUnregisterOnShutdown.Empty();
	PropertiesTypesToUnregisterOnShutdown.Empty();

	UnregisterPropertySectionMappings();

	InterchangeEditorPipelineStyle = nullptr;
}

TSharedRef<FPropertySection> FInterchangeEditorPipelinesModule::RegisterPropertySection(FPropertyEditorModule& PropertyModule, FName ClassName, FName SectionName, FText DisplayName)
{
	TSharedRef<FPropertySection> PropertySection = PropertyModule.FindOrCreateSection(ClassName, SectionName, DisplayName);
	RegisteredPropertySections.Add(ClassName, SectionName);

	return PropertySection;
}

void FInterchangeEditorPipelinesModule::RegisterPropertySectionMappings()
{
	const FName PropertyEditorModuleName("PropertyEditor");
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>(PropertyEditorModuleName);

	//We add number in front of the section name because the property editor is ordering alphabetically. Since we set the display name, the section name in the UI are correct.

	// Assets
	{
		TSharedRef<FPropertySection> Section = RegisterPropertySection(PropertyModule, "InterchangeGenericAssetsPipeline", "General", LOCTEXT("General", "General"));
		Section->AddCategory("Common");
		Section->AddCategory("Conflicts");
	}

	// Meshes
	{
		TSharedRef<FPropertySection> Section = RegisterPropertySection(PropertyModule, "InterchangeGenericAssetsPipeline", "0 Meshes", LOCTEXT("Meshes", "Meshes"));
		Section->AddCategory("Common Meshes");
	}

	// Static Meshes
	{
		TSharedRef<FPropertySection> Section = RegisterPropertySection(PropertyModule, "InterchangeGenericMeshPipeline", "1 StaticMeshes", LOCTEXT("Static Meshes", "Static Meshes"));
		Section->AddCategory("Static Meshes");
	}

	// Skeletal Meshes
	{
		TSharedRef<FPropertySection> Section = RegisterPropertySection(PropertyModule, "InterchangeGenericMeshPipeline", "2 SkeletalMeshes", LOCTEXT("Skeletal Meshes", "Skeletal Meshes"));
		Section->AddCategory("Common Skeletal Meshes and Animations");
		Section->AddCategory("Skeletal Meshes");
	}

	// Animation
	{
		TSharedRef<FPropertySection> Section = RegisterPropertySection(PropertyModule, "InterchangeGenericAnimationPipeline", "3 AnimationSequences", LOCTEXT("Animations", "Animations"));
		Section->AddCategory("Common Skeletal Meshes and Animations");
		Section->AddCategory("Animations");
	}

	// Materials
	{
		TSharedRef<FPropertySection> Section = RegisterPropertySection(PropertyModule, "InterchangeGenericMaterialPipeline", "4 Materials", LOCTEXT("Materials", "Materials"));
		Section->AddCategory("Materials");
	}

	// Textures
	{
		TSharedRef<FPropertySection> Section = RegisterPropertySection(PropertyModule, "InterchangeGenericTexturePipeline", "5 Textures", LOCTEXT("Textures", "Textures"));
		Section->AddCategory("Textures");
		Section->AddCategory("Volumes");
	}
}

void FInterchangeEditorPipelinesModule::UnregisterPropertySectionMappings()
{
	const FName PropertyEditorModuleName("PropertyEditor");
	FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>(PropertyEditorModuleName);

	if (!PropertyModule)
	{
		return;
	}

	for (TMultiMap<FName, FName>::TIterator PropertySectionIterator = RegisteredPropertySections.CreateIterator(); PropertySectionIterator; ++PropertySectionIterator)
	{
		PropertyModule->RemoveSection(PropertySectionIterator->Key, PropertySectionIterator->Value);
		PropertySectionIterator.RemoveCurrent();
	}

	RegisteredPropertySections.Empty();
}

#undef LOCTEXT_NAMESPACE
