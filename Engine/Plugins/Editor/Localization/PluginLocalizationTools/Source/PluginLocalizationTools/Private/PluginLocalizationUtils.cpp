// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PluginLocalizationUtils.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "PluginDescriptor.h"
#include "PluginLocalizationToolsSettings.h"
#include "UObject/Package.h"
#include "UObject/TextProperty.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlOperation.h"
#include "SourceControlOperations.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Logging/MessageLog.h"

#define LOCTEXT_NAMESPACE "PluginLocalizationTools"

DEFINE_LOG_CATEGORY(LogPluginLocalizationTools);

namespace UE::PluginLocalizationUtils
{
	TAutoConsoleVariable<bool> CVarPluginLocalization(
		TEXT("PluginLocalization.AllowPluginLocalization"),
		false,
		TEXT("Whether or not to allow the Plugin Localization Validation during Save/PreSubmit"),
		ECVF_Default);

	static const FName MessageLogName = TEXT("Plugin Localization");

	FLogMessage MakeLogMessage(const FText& Msg, EMessageSeverity::Type Severity)
	{
		FLogMessage Message;
		Message.Severity = Severity;
		Message.Message = Msg;

		return MoveTemp(Message);
	}

	static bool ObjectHasLocalizableText(const UObject* Object)
	{
		for (TPropertyValueIterator<FTextProperty> It(Object->GetClass(), Object); It; ++It)
		{
			const FText* Text = static_cast<const FText*>(It.Value());
			if (Text && Text->ShouldGatherForLocalization())
			{
				return true;
			}
		}
		return false;
	}

	bool PackageHasLocalizableText(const UPackage* Package)
	{
		if (!Package)
		{
			return false;
		}

		/**
		* Package->RequiresLocalizationGather() can return a false positive, to avoid these instances it would be necessary to turn on the deep scan setting.
		*/
		const bool bSimpleScan = !GetDefault<UPluginLocalizationToolsSettings>()->bDeepScan;
		if (Package->RequiresLocalizationGather() && bSimpleScan)
		{
			return true;
		}

		if (!Package->IsDirty() && bSimpleScan)
		{
			return false;
		}

		bool bFound = false;
		ForEachObjectWithPackage(Package, [&bFound](UObject* Object)
		{
			if (ObjectHasLocalizableText(Object))
			{
				bFound = true;
				return false; // stop iterating
			}
			return true;
		}, EGetObjectsFlags::IncludeNestedObjects);
		return bFound;
	}

	const FName FindPackageMountPointName(FStringView PackageName)
	{
		if (!FPackageName::IsValidLongPackageName(PackageName))
		{
			return FName();
		}

		// Plugin content mounts at /<PluginName>/, so try the fast lookup first.
		const FName MountPointName = FPackageName::GetPackageMountPoint(PackageName, /*InWithoutSlashes*/ true);
		return MoveTempIfPossible(MountPointName);
	}

	TSharedPtr<IPlugin> FindOwningPlugin(const FString MountPointString)
	{
		if (MountPointString.IsEmpty())
		{
			return nullptr;
		}

		const FString MountedAssetPath = FString::Printf(TEXT("/%s/"), *MountPointString);

		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(MountPointString);
		if (Plugin.IsValid() && Plugin->CanContainContent() && Plugin->GetMountedAssetPath() == MountedAssetPath)
		{
			return Plugin;
		}

		// Fallback for plugins whose mount point differs from their name.
		for (const TSharedRef<IPlugin>& ContentPlugin : IPluginManager::Get().GetEnabledPluginsWithContent())
		{
			if (ContentPlugin->GetMountedAssetPath() == MountedAssetPath)
			{
				return ContentPlugin;
			}
		}

		return nullptr;
	}

	/** Absolute, slash-normalised form of a path, which is what the gather path filters are expressed in. */
	static FString NormalizeFull(const FString& InPath)
	{
		FString Result = FPaths::ConvertRelativePathToFull(InPath);
		FPaths::NormalizeFilename(Result);
		return Result;
	}

	/** A directory path with a guaranteed single trailing slash, so prefix tests respect directory boundaries. */
	static FString NormalizeDir(const FString& InPath)
	{
		FString Result = NormalizeFull(InPath);
		if (!Result.IsEmpty() && !Result.EndsWith(TEXT("/"), ESearchCase::CaseSensitive))
		{
			Result.AppendChar(TEXT('/'));
		}
		return Result;
	}

	static constexpr int32 MaxParentDirsToWalk = 64;

	TArray<FString> FindValidLocalizationTargets(const IPlugin& Plugin)
	{
		TArray<FString> Targets;

		FString NormalizedFilename = NormalizeFull(Plugin.GetBaseDir());
		const FString StartDir = NormalizeDir(NormalizedFilename);

		FString CurrentDir = StartDir;
		for (int32 Depth = 0; Depth < MaxParentDirsToWalk && !CurrentDir.IsEmpty(); ++Depth)
		{

			TArray<FString> FoundFiles;
			IFileManager::Get().FindFiles(FoundFiles, *(CurrentDir + TEXT("*.uplugin")), true, false);
			if (FoundFiles.Num() > 0)
			{
				FString PluginName = FPaths::GetBaseFilename(CurrentDir + FoundFiles[0]);
				if (PluginName != Plugin.GetName())
				{
					Targets.Add(PluginName);
				}
			}

			FoundFiles.Reset();
			IFileManager::Get().FindFiles(FoundFiles, *(CurrentDir + TEXT("*.uproject")), true, false);
			if (FoundFiles.Num() > 0)
			{
				FString ProjectName = FPaths::GetBaseFilename(CurrentDir + FoundFiles[0]);
				Targets.Add(ProjectName);
				// The project is the outermost boundary that can own a localization target.
				break;
			}

			// Step up one level. Do NOT normalise before the empty check: FPaths::GetPath returns ""
			// at the filesystem root.
			const FString ChoppedDir = CurrentDir.LeftChop(1);
			const FString ParentPath = FPaths::GetPath(ChoppedDir);
			if (ParentPath.IsEmpty() || ParentPath == ChoppedDir)
			{
				break;
			}

			const FString ParentDir = NormalizeDir(ParentPath);
			if (ParentDir == CurrentDir)
			{
				break;
			}
			CurrentDir = ParentDir;
		}

		return MoveTempIfPossible(Targets);
	}

	bool PluginHasLocalizationTargets(const IPlugin& Plugin)
	{
		return Plugin.GetDescriptor().LocalizationTargets.Num() > 0;
	}

	bool IsGameFeaturePlugin(const IPlugin& Plugin)
	{
		const FString PluginsFolderRoot = (Plugin.GetLoadedFrom() == EPluginLoadedFrom::Project) ? FPaths::ProjectPluginsDir() : FPaths::EnginePluginsDir();
		FString PluginPathRelativeToDomain = Plugin.GetBaseDir();
		if (FPaths::MakePathRelativeTo(PluginPathRelativeToDomain, *PluginsFolderRoot))
		{
			PluginPathRelativeToDomain = TEXT("/") + PluginPathRelativeToDomain + TEXT("/");
		}
		else
		{
			PluginPathRelativeToDomain = FString();
		}

		return PluginPathRelativeToDomain.StartsWith(TEXT("/GameFeatures/"));
	}

	bool ShouldCheckPlugin(const IPlugin& Plugin)
	{
		if (Plugin.GetLoadedFrom() == EPluginLoadedFrom::Engine)
		{
			return GetDefault<UPluginLocalizationToolsSettings>()->bIncludeEnginePlugins;
		}

		if (GetDefault<UPluginLocalizationToolsSettings>()->bUseGameFeaturePluginsOnly)
		{
			return IsGameFeaturePlugin(Plugin);
		}

		return true;
	}

	bool CanEditPluginDescriptor(const IPlugin& Plugin, FText* OutReason)
	{
		auto Fail = [OutReason](const FText& Reason)
		{
			if (OutReason)
			{
				*OutReason = Reason;
			}
			return false;
		};

		if (Plugin.GetDescriptor().bInstalled)
		{
			return Fail(LOCTEXT("InstalledPlugin", "This plugin was installed from Fab/Marketplace and can't be edited."));
		}
		if (FApp::IsEngineInstalled() && Plugin.GetLoadedFrom() == EPluginLoadedFrom::Engine)
		{
			return Fail(LOCTEXT("InstalledEnginePlugin", "Engine plugins can't be edited in an installed engine."));
		}
		if (FApp::IsInstalled() && Plugin.GetType() != EPluginType::Mod && Plugin.GetType() != EPluginType::Project)
		{
			return Fail(LOCTEXT("InstalledProject", "Only mod/project plugins can be edited in an installed build."));
		}
		return true;
	}

	bool EditPluginDescriptor(const TSharedPtr<IPlugin> Plugin, FText& OutError, bool bShowNotification)
	{
		if (!Plugin.IsValid())
		{
			return false;
		}

		const FString DescriptorPath = Plugin->GetDescriptorFileName();
		FText Error;
		UE::PluginLocalizationUtils::EPrepareForEditResult SccResult = UE::PluginLocalizationUtils::PrepareFileForEdit(DescriptorPath, Error);

		if (SccResult == UE::PluginLocalizationUtils::EPrepareForEditResult::Failed)
		{
			OutError = FText::Format(LOCTEXT("SccFailed", "Couldn't check out or write {0}. {1}"), FText::FromString(DescriptorPath), Error);
			if (bShowNotification)
			{
				UE::PluginLocalizationUtils::ShowNotification(OutError, false);
			}
			return false;
		}
		else if (SccResult == UE::PluginLocalizationUtils::EPrepareForEditResult::NeedsMakeWritable)
		{
			const bool bRemoveReadOnly = FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*DescriptorPath, false);
			if (!bRemoveReadOnly || IFileManager::Get().IsReadOnly(*DescriptorPath))
			{
				OutError = FText::Format(LOCTEXT("ReadOnly", "Couldn't check out or write {0}. The file is 'Read Only'"), FText::FromString(DescriptorPath));
				if (bShowNotification)
				{
					UE::PluginLocalizationUtils::ShowNotification(OutError, false);
				}
				return false;
			}
		}

		return true;
	}

	bool AddModularLocalizationTarget(TSharedPtr<IPlugin> Plugin, FText& OutError, bool bShowNotification)
	{
		const FString LocalizatinoTarget = Plugin->GetName();

		if (!UE::PluginLocalizationUtils::CanEditPluginDescriptor(*Plugin, &OutError))
		{
			if (bShowNotification)
			{
				UE::PluginLocalizationUtils::ShowNotification(OutError, false);
			}
			return false;
		}

		if (!UE::PluginLocalizationUtils::EditPluginDescriptor(Plugin, OutError, bShowNotification))
		{
			UE_LOGF(LogPluginLocalizationTools, Warning, "%ls", *OutError.ToString());
			return false;
		}

		FPluginDescriptor NewDescriptor = Plugin->GetDescriptor();
		if (!NewDescriptor.LocalizationTargets.ContainsByPredicate([LocalizatinoTarget](const FLocalizationTargetDescriptor& Descriptor)
			{
				return Descriptor.Name.Compare(LocalizatinoTarget, ESearchCase::IgnoreCase) == 0;
			}))
		{
			FLocalizationTargetDescriptor LocalizationTargetDescriptor(LocalizatinoTarget, ELocalizationTargetDescriptorLoadingPolicy::Always, ELocalizationConfigGenerationPolicy::Auto);
			NewDescriptor.LocalizationTargets.Add(MoveTemp(LocalizationTargetDescriptor));

			FText FailReason;
			if (!Plugin->UpdateDescriptor(NewDescriptor, FailReason))
			{
				OutError = FText::Format(LOCTEXT("AddLocTargetFail", "Failed to update {0}: {1}"), FText::FromString(LocalizatinoTarget), FailReason);
				if (bShowNotification)
				{
					UE::PluginLocalizationUtils::ShowNotification(OutError, false);
				}
				return false;
			}
		}

		return true;
	}

	FText MakeMissingTargetsMessage(const FString PluginName)
	{
		return FText::Format(
			LOCTEXT("MissingTargets", "[LOCALIZATION] Plugin '{0}' has assets with localized text, but no localization targets. Add one in Tools->Plugin Localization Targets."),
			FText::FromString(PluginName));
	}

	EPrepareForEditResult PrepareFileForEdit(const FString& File, FText& OutError)
	{
		ISourceControlModule& SCC = ISourceControlModule::Get();
		bool bReadOnly = IFileManager::Get().IsReadOnly(*File);

		if (!bReadOnly)
		{
			return EPrepareForEditResult::Ready;
		}

		if (!SCC.IsEnabled() || !SCC.GetProvider().IsAvailable())
		{
			return EPrepareForEditResult::NeedsMakeWritable;
		}

		ISourceControlProvider& Provider = SCC.GetProvider();
		if (!Provider.UsesCheckout())
		{
			return EPrepareForEditResult::NeedsMakeWritable;
		}

		FSourceControlStatePtr State = Provider.GetState(File, EStateCacheUsage::ForceUpdate);
		if (!State.IsValid()) 
		{
			OutError = FText::Format(LOCTEXT("InvalidState", "{0} is not in a valid state"), FText::FromString(File));
			return EPrepareForEditResult::Failed; 
		}
		if (State->IsCheckedOut() || State->IsAdded())
		{
			bReadOnly = IFileManager::Get().IsReadOnly(*File);
			return bReadOnly ? EPrepareForEditResult::NeedsMakeWritable : EPrepareForEditResult::Ready;
		}

		if (!State->IsCurrent())
		{
			OutError = LOCTEXT("ShouldGetLatest", "Not at latest revision. Get latest first.");
			return EPrepareForEditResult::Failed;
		}

		if (State->CanCheckout())
		{
			if (Provider.Execute(ISourceControlOperation::Create<FCheckOut>(), File) == ECommandResult::Succeeded)
			{
				bReadOnly = IFileManager::Get().IsReadOnly(*File);
				return bReadOnly ? EPrepareForEditResult::NeedsMakeWritable : EPrepareForEditResult::Ready;
			}
			
			OutError = FText::Format(LOCTEXT("ShouldCheckoutFailed", "Could not checked out {0}"), FText::FromString(File));
			return EPrepareForEditResult::Failed;
		}
		else
		{
			FString Who;
			if (State->IsCheckedOutOther(&Who))
			{
				OutError = FText::Format(LOCTEXT("CheckedByOther", "Checkout failed; Checked out by {0}"), FText::FromString(Who));
				return EPrepareForEditResult::Failed;
			}
		}

		// File is Read-Only, and while it is under source control, we were unable to check it out.
		OutError = FText::Format(LOCTEXT("ShouldCheckout", "Unable to checkout {0} which is read-only"), FText::FromString(File));
		return EPrepareForEditResult::Failed;
	}

	bool IsRequiredLocalizationTarget(const IPlugin& Plugin)
	{
		const TArray<FString>& RequiredRootPaths = GetDefault<UPluginLocalizationToolsSettings>()->ForceLocalizationRootPaths;
		if (RequiredRootPaths.IsEmpty())
		{
			return true;
		}

		FString PluginPath = FPaths::GetPath(Plugin.GetDescriptorFileName());
		FString ProjectPath = FPaths::GetPath(FPaths::GetProjectFilePath());

		PluginPath.RemoveFromStart(ProjectPath);

		bool bResult = false;
		for (int Index = 0; Index < RequiredRootPaths.Num() && !bResult; ++Index)
		{
			const FString& RootPath = RequiredRootPaths[Index];

			// Since we know PluginPath is a direct subpath of ProjectPath, so if <ProjectPath>/<RootPath> exists then comparing PluginPath and RootPath is valid
			if (!FPaths::DirectoryExists(FPaths::Combine(ProjectPath, RootPath)))
			{
				continue;
			}

			// RootPath are guarenteed by design to be a full path under the project path, so if PluginPath is a sub path of RootPath it should start with RootPath.
			if (PluginPath.StartsWith(RootPath))
			{
				// we determined that the paths match at the start, so check if the paths are equal or the path portion of PluginPath which is past RootPath is a legal path starting with a slash.
				bResult = PluginPath.Len() == RootPath.Len() || PluginPath[RootPath.Len()] == '/';
			}
		}

		return bResult;
	}

	void ShowNotification(const FText& Text, bool bSuccess)
	{
		FNotificationInfo Info(Text);
		Info.ExpireDuration = bSuccess ? 4.f : 8.f;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		}
	}

	void LogChangeMessages(const TArray<FLogMessage>& Messages)
	{
		FMessageLog DataValidationLog(MessageLogName);
		DataValidationLog.SetCurrentPage(LOCTEXT("MessageLogPageTitle", "Plugin localization results:"));

		for (const FLogMessage& Message : Messages)
		{
			switch (Message.Severity)
			{
			case EMessageSeverity::Error:
				DataValidationLog.Error(Message.Message);
				break;

			case EMessageSeverity::Warning:
				DataValidationLog.Warning(Message.Message);
				break;

			default:
				DataValidationLog.Info(Message.Message);
				break;
			}
		}

		if (Messages.Num() > 0)
		{
			DataValidationLog.Open();
		}
	}
}

#undef LOCTEXT_NAMESPACE
