// Copyright Epic Games, Inc. All Rights Reserved.

#include "PluginToolset.h"

#include "Features/IPluginsEditorFeature.h"
#include "Features/EditorFeatures.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "PluginDescriptor.h"
#include "PluginUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PluginToolset)

// --- Helpers ---
namespace UE::PluginToolset::Private
{
	void RaiseError(const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(	FString::Printf(TEXT("PluginToolset: %s"), *Message));
	}

	FPluginTemplateDescriptionToolsetInfo ToToolsetTemplateDescription(FPluginTemplateDescription& PluginTemplate)
	{
		FPluginTemplateDescriptionToolsetInfo ToolsetInfo;
		ToolsetInfo.Name = PluginTemplate.Name;
		ToolsetInfo.Description = PluginTemplate.Description;
		ToolsetInfo.OnDiskPath = PluginTemplate.OnDiskPath;
		PluginTemplate.UpdatePluginNameTextWhenTemplateSelected(ToolsetInfo.DefaultTemplateName);
		ToolsetInfo.bCanBePlacedInEngine = PluginTemplate.bCanBePlacedInEngine && !FApp::IsInstalled();
		return ToolsetInfo;
	}

	bool ToolsetTemplateDescriptionMatches(const FPluginTemplateDescriptionToolsetInfo& ToolsetInfo, 
		const FPluginTemplateDescription& PluginTemplate)
	{
		return ToolsetInfo.Name.EqualTo(PluginTemplate.Name) && ToolsetInfo.Description.EqualTo(PluginTemplate.Description)
			&& ToolsetInfo.OnDiskPath == PluginTemplate.OnDiskPath;
	}
}


// --- Read Methods ---

TArray<FString> UPluginToolset::ListEnabledPlugins()
{
	TArray<FString> Names;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		Names.Add(Plugin->GetName());
	}
	Names.Sort();
	return Names;
}

TArray<FString> UPluginToolset::ListDiscoveredPlugins()
{
	TArray<FString> Names;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		Names.Add(Plugin->GetName());
	}
	Names.Sort();
	return Names;
}

FPluginToolsetInfo UPluginToolset::GetPluginInfo(const FString& PluginName)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	if (!Plugin.IsValid())
	{
		UE::PluginToolset::Private::RaiseError(FString::Printf(TEXT("Plugin could not be found: %s"), *PluginName));
		return FPluginToolsetInfo();
	}

	const FPluginDescriptor& Desc = Plugin->GetDescriptor();

	FPluginToolsetInfo Info;
	Info.Description = Desc.Description;
	Info.Version = Desc.Version;
	Info.VersionName = Desc.VersionName;
	Info.BaseDir = Plugin->GetBaseDir();
	Info.ContentDir = Plugin->GetContentDir();
	Info.DescriptorPath = Plugin->GetDescriptorFileName();
	Info.MountedAssetPath = Plugin->GetMountedAssetPath();
	return Info;
}

bool UPluginToolset::IsEnabled(const FString& PluginName)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	if (!Plugin.IsValid())
	{
		UE::PluginToolset::Private::RaiseError(FString::Printf(TEXT("Plugin could not be found: %s"), *PluginName));
		return false;
	}
	return Plugin->IsEnabled();
}

FString UPluginToolset::GetPluginForAsset(const FString& AssetPath)
{
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent())
	{
		const FString MountedPath =	Plugin->GetMountedAssetPath();
		if (!MountedPath.IsEmpty() && AssetPath.StartsWith(MountedPath))
		{
			return Plugin->GetName();
		}
	}
	UE::PluginToolset::Private::RaiseError(FString::Printf(TEXT("No plugin contains asset: %s"),*AssetPath));
	return FString();
}

// --- Plugin Templates  ---

TArray<FPluginTemplateDescriptionToolsetInfo> UPluginToolset::GetPluginTemplateDescriptions()
{
	TArray<FPluginTemplateDescriptionToolsetInfo> ToolsetResult;
	if (IModularFeatures::Get().IsModularFeatureAvailable(EditorFeatures::PluginsEditor))
	{
		const IPluginsEditorFeature& PluginEditor = 
			IModularFeatures::Get().GetModularFeature<IPluginsEditorFeature>(EditorFeatures::PluginsEditor);
		const TArray<TSharedRef<FPluginTemplateDescription>>& DefaultDescriptions = PluginEditor.GetDefaultPluginTemplates();
		const TArray<TSharedRef<FPluginTemplateDescription>>& AddedDescriptions = PluginEditor.GetAddedPluginTemplates();

		ToolsetResult.Reserve(DefaultDescriptions.Num() + AddedDescriptions.Num());

		for (const TSharedRef<FPluginTemplateDescription>& Description : DefaultDescriptions)
		{
			ToolsetResult.Emplace(UE::PluginToolset::Private::ToToolsetTemplateDescription(*Description));
		}
		for (const TSharedRef<FPluginTemplateDescription>& Description : AddedDescriptions)
		{
			ToolsetResult.Emplace(UE::PluginToolset::Private::ToToolsetTemplateDescription(*Description));
		}
	}

	return ToolsetResult;
}

TSharedPtr<FPluginTemplateDescription> UPluginToolset::FindPluginTemplateDescriptionForToolsetInfo(
	const FPluginTemplateDescriptionToolsetInfo& PluginTemplateInfo)
{
	if (IModularFeatures::Get().IsModularFeatureAvailable(EditorFeatures::PluginsEditor))
	{
		const IPluginsEditorFeature& PluginEditor = 
			IModularFeatures::Get().GetModularFeature<IPluginsEditorFeature>(EditorFeatures::PluginsEditor);
		const TArray<TSharedRef<FPluginTemplateDescription>>& DefaultDescriptions = PluginEditor.GetDefaultPluginTemplates();
		for (const TSharedRef<FPluginTemplateDescription>& Description : DefaultDescriptions)
		{
			if (UE::PluginToolset::Private::ToolsetTemplateDescriptionMatches(PluginTemplateInfo, *Description))
			{
				return Description;
			}
		}
		const TArray<TSharedRef<FPluginTemplateDescription>>& AddedDescriptions = PluginEditor.GetAddedPluginTemplates();
		for (const TSharedRef<FPluginTemplateDescription>& Description : AddedDescriptions)
		{
			if (UE::PluginToolset::Private::ToolsetTemplateDescriptionMatches(PluginTemplateInfo, *Description))
			{
				return Description;
			}
		}
	}
	return TSharedPtr<FPluginTemplateDescription>();
}

// --- Plugin Creation ---

FString UPluginToolset::GeneratePluginFolderPath(FPluginTemplateDescription& PluginTemplate, bool bPlaceInEngine)
{
	FString PluginFolderPath = bPlaceInEngine ?
		IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*FPaths::EnginePluginsDir()) :
		IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*FPaths::ProjectPluginsDir());
	FPaths::MakePlatformFilename(PluginFolderPath);
	PluginTemplate.UpdatePathWhenTemplateSelected(PluginFolderPath);

	return PluginFolderPath;
}

bool UPluginToolset::ValidateNewPluginNameAndLocationInternal(
	const FString& PluginName,
	const FString& RelativePluginLocation,
	const bool bPlaceInEngine,
	FPluginTemplateDescription& PluginTemplate,
	FString& OutAbsolutePluginLocation)
{
	if (bPlaceInEngine && !PluginTemplate.bCanBePlacedInEngine)
	{
		UE::PluginToolset::Private::RaiseError(FString::Printf(TEXT("Plugin template %s cannot be placed in engine as requested."), *PluginTemplate.Name.ToString()));
		return false;
	}

	OutAbsolutePluginLocation = GeneratePluginFolderPath(PluginTemplate, bPlaceInEngine) / RelativePluginLocation;

	FText FailReason;
	if (!FPluginUtils::ValidateNewPluginNameAndLocation(PluginName, OutAbsolutePluginLocation, &FailReason))
	{
		UE::PluginToolset::Private::RaiseError(FailReason.ToString());
		return false;
	}
	const FString PluginFilePath = FPluginUtils::GetPluginFilePath(OutAbsolutePluginLocation, PluginName);

	if (!PluginTemplate.ValidatePathForPlugin(PluginFilePath, FailReason))
	{
		UE::PluginToolset::Private::RaiseError(FailReason.ToString());
		return false;
	}
	return true;
}

bool UPluginToolset::IsPluginCreationAllowed()
{
	bool bCreateEnabled = true;
	GConfig->GetBool(TEXT("EditorSettings"), TEXT("bCanCreatePluginsFromBrowser"), bCreateEnabled, GEditorIni);
	if (!bCreateEnabled)
	{
		UE::PluginToolset::Private::RaiseError(TEXT("Plugin creation is disabled in Editor Settings."));
		return false;
	}
	return true;
}

bool UPluginToolset::ValidateNewPluginNameAndLocation(
	const FString& PluginName,
	const FString& RelativePluginLocation,
	const bool bPlaceInEngine,
	const FPluginTemplateDescriptionToolsetInfo& TemplateInfo)
{
	TSharedPtr<FPluginTemplateDescription> Template = FindPluginTemplateDescriptionForToolsetInfo(TemplateInfo);
	if (!Template.IsValid())
	{
		UE::PluginToolset::Private::RaiseError(TEXT("Could not find a plugin template matching the provided TemplateInfo."));
		return false;
	}

	FString AbsolutePluginLocationUnused;
	return ValidateNewPluginNameAndLocationInternal(PluginName, RelativePluginLocation,
		bPlaceInEngine, *Template, AbsolutePluginLocationUnused);
}

FString UPluginToolset::CreatePlugin(
	const FString& PluginName,
	const FString& RelativePluginLocation,
	const bool bPlaceInEngine,
	const FPluginTemplateDescriptionToolsetInfo& TemplateInfo,
	const FString& Description)
{
	if (!IsPluginCreationAllowed())
	{
		return FString();
	}
	TSharedPtr<FPluginTemplateDescription> Template = FindPluginTemplateDescriptionForToolsetInfo(TemplateInfo);
	if (!Template.IsValid())
	{
		UE::PluginToolset::Private::RaiseError(TEXT("Could not find a plugin template matching the provided TemplateInfo."));
		return FString();
	}

	FString AbsolutePluginLocation;
	if (!ValidateNewPluginNameAndLocationInternal(PluginName, RelativePluginLocation,
		bPlaceInEngine, *Template, AbsolutePluginLocation))
	{
		return FString();
	}

	FPluginUtils::FNewPluginParamsWithDescriptor CreationParams;
	CreationParams.TemplateFolders.Add(Template->OnDiskPath);
	CreationParams.Descriptor.bCanContainContent = Template->bCanContainContent;
	CreationParams.Descriptor.FriendlyName = PluginName;
	CreationParams.Descriptor.Version = 1;
	CreationParams.Descriptor.VersionName = TEXT("1.0");
	CreationParams.Descriptor.Category = TEXT("Other");
	CreationParams.Descriptor.Description = Description;
	CreationParams.PostCreatePythonScriptPath = Template->PostCreatePythonScriptPath;
	CreationParams.PostCreatePythonScriptArguments = Template->PostCreatePythonScriptArguments;

	Template->CustomizeDescriptorBeforeCreation(CreationParams.Descriptor);

	FText FailReason;
	FPluginUtils::FLoadPluginParams LoadParams;
	LoadParams.bEnablePluginInProject = true;
	LoadParams.bUpdateProjectPluginSearchPath = true;
	LoadParams.OutFailReason = &FailReason;

	TSharedPtr<IPlugin> NewPlugin = FPluginUtils::CreateAndLoadNewPlugin(
		PluginName, AbsolutePluginLocation, CreationParams, LoadParams);
	if (!NewPlugin.IsValid())
	{
		UE::PluginToolset::Private::RaiseError(FailReason.ToString());
		return FString();
	}

	Template->OnPluginCreated(NewPlugin);
	return NewPlugin->GetDescriptorFileName();
}

// --- Plugin Management ---

bool UPluginToolset::IsPluginModificationAllowed()
{
	bool bValue = true;
	GConfig->GetBool(TEXT("EditorSettings"), TEXT("bCanModifyPluginsFromBrowser"), bValue, GEditorIni);
	if (!bValue)
	{
		UE::PluginToolset::Private::RaiseError(TEXT("Plugin modification is disabled in Editor Settings."));
		return false;
	}
	return true;
}

bool UPluginToolset::SetPluginEnabled(const FString& PluginName, bool bEnabled)
{
	if (!IsPluginModificationAllowed())
	{
		return false;
	}
	if (!IPluginManager::Get().FindPlugin(PluginName).IsValid())
	{
		UE::PluginToolset::Private::RaiseError(FString::Printf(TEXT("Plugin could not be found: %s"), *PluginName));
		return false;
	}
	FText FailReason;
	if (!IProjectManager::Get().SetPluginEnabled(PluginName, bEnabled, FailReason))
	{
		UE::PluginToolset::Private::RaiseError(FailReason.ToString());
		return false;
	}
	return true;
}
