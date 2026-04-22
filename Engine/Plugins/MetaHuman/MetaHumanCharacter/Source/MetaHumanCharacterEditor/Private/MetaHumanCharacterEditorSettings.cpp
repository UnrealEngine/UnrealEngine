// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanSDKSettings.h"
#include "MetaHumanCharacterEditorLog.h"
#include "Logging/MessageLog.h"
#include "MetaHumanSDKEditor.h"
#include "Misc/ConfigCacheIni.h"
#include "ObjectTools.h"
#include "Misc/TransactionObjectEvent.h"
#include "Engine/Texture.h"
#include "Editor/EditorEngine.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Algo/Transform.h"
#include "Algo/AllOf.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/MessageDialog.h"
#include "Interfaces/IProjectManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorSettings"

extern UNREALED_API UEditorEngine* GEditor;

namespace UE::MetaHuman::Private
{
	static bool CanUpdateVirtualTextureSupport(TArray<UMetaHumanCharacter*>& OutOpenCharacters)
	{
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();

		const TArray<UObject*> OpenAssets = AssetEditorSubsystem->GetAllEditedAssets();

		Algo::TransformIf(OpenAssets,
						  OutOpenCharacters,
						  [](UObject* Asset)
						  {
							  return Asset->IsA<UMetaHumanCharacter>();
						  },
						  [](UObject* Asset)
						  {
							  return Cast<UMetaHumanCharacter>(Asset);
						  });

		if (!OutOpenCharacters.IsEmpty())
		{
			// Get confirmation from the user that its ok to proceed
			const FText Title = LOCTEXT("UpdateVTSupport_Title", "Change Virtual Texture Support");
			const FText Message = LOCTEXT("UpdateVTSupport_CloseAssetsMessage", "Changing Virtual Texture support for MetaHuman Characters requires"
																				" currently opened editors to be closed and reopened. Would you like to continue?");
			const EAppReturnType::Type Response = FMessageDialog::Open(EAppMsgCategory::Warning, EAppMsgType::YesNo, Message, Title);
			if (Response == EAppReturnType::No)
			{
				return false;
			}
		}

		return true;
	}
}

void UMetaHumanCharacterEditorSettings::PostInitProperties()
{
	Super::PostInitProperties();

	// Only run migration for the CDO.
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// One-time migration from EditorPerProjectUserSettings to project-level config (DefaultEditor.ini).
	// Previously this class used config=EditorPerProjectUserSettings which saved per-user.
	if (GConfig && FPaths::FileExists(GEditorPerProjectIni))
	{
		const TCHAR* OldConfigSection = TEXT("/Script/MetaHumanCharacterEditor.MetaHumanCharacterEditorSettings");

		if (GConfig->DoesSectionExist(OldConfigSection, GEditorPerProjectIni))
		{
			// Load old values now so settings are correct immediately.
			LoadConfig(StaticClass(), *GEditorPerProjectIni);

			if (!TryUpdateDefaultConfigFile())
			{
				const FString AbsConfigPath = FPaths::ConvertRelativePathToFull(GetDefaultConfigFilename());

				FMessageLog(UE::MetaHuman::MessageLogName)
					.Warning(LOCTEXT("MigrateConfigFailed",
						"Failed to migrate MetaHuman Character Editor settings to project config. "
						"Please ensure the config file is writable or checked out from source control: "))
					->AddToken(FURLToken::Create(
						FString::Printf(TEXT("file://%s"), *AbsConfigPath),
						FText::FromString(AbsConfigPath)));

				FMessageLog(UE::MetaHuman::MessageLogName)
					.Open();
			}
			else
			{
				GConfig->EmptySection(OldConfigSection, GEditorPerProjectIni);

				const bool bRemoveFromCache = false;
				GConfig->Flush(bRemoveFromCache, GEditorPerProjectIni);

				UE_LOGF(LogMetaHumanCharacterEditor, Log,
					"Migrated MetaHumanCharacterEditorSettings from EditorPerProjectUserSettings to project config: %ls.",
					*GetClass()->GetConfigName());
			}
		}
	}
}

UMetaHumanCharacterEditorSettings::UMetaHumanCharacterEditorSettings()
{
	// Set the initial value of MigratePackagePath to be same as the one defined for cinematic characters in the SDK settings
	const UMetaHumanSDKSettings* MetaHumanSDKSettings = GetDefault<UMetaHumanSDKSettings>();
	MigratedPackagePath = MetaHumanSDKSettings->CinematicImportPath;

	DefaultRenderingQualityProfiles =
	{
		FMetaHumanCharacterRenderingQualityProfile::Epic,
		FMetaHumanCharacterRenderingQualityProfile::High,
		FMetaHumanCharacterRenderingQualityProfile::Medium
	};

	IAssetRegistry::GetChecked().OnAssetRemoved().AddUObject(this, &UMetaHumanCharacterEditorSettings::OnAssetRemoved);
}

TArray<FMetaHumanCharacterRenderingQualityProfile> UMetaHumanCharacterEditorSettings::GetAllRenderingQualityProfiles() const
{
	TArray<FMetaHumanCharacterRenderingQualityProfile> Result;
	Result.Reserve(DefaultRenderingQualityProfiles.Num() + UserRenderingQualityProfiles.Num());
	Result.Append(DefaultRenderingQualityProfiles);
	Result.Append(UserRenderingQualityProfiles);
	return Result;
}

int32 UMetaHumanCharacterEditorSettings::GetAllRenderingQualityProfilesNum() const
{
	return DefaultRenderingQualityProfiles.Num() + UserRenderingQualityProfiles.Num();
}

FMetaHumanCharacterRenderingQualityProfile UMetaHumanCharacterEditorSettings::GetRenderingQualityProfile(const int32 InIndex) const
{
	if (!ensureMsgf(IsValidRenderingQualityProfileIndex(InIndex), TEXT("Invalid profile index %d"), InIndex))
	{
		return FMetaHumanCharacterRenderingQualityProfile::Invalid;
	}

	if (InIndex < DefaultRenderingQualityProfiles.Num())
	{
		return DefaultRenderingQualityProfiles[InIndex];
	}

	return UserRenderingQualityProfiles[GetUserRenderingQualityProfileIndex(InIndex)];
}

void UMetaHumanCharacterEditorSettings::SetRenderingQualityProfile(const int32 InIndex, const FMetaHumanCharacterRenderingQualityProfile& InProfile)
{
	if (!ensureMsgf(IsValidRenderingQualityProfileIndex(InIndex), TEXT("Invalid profile index %d"), InIndex))
	{
		return;
	}

	if (InIndex < DefaultRenderingQualityProfiles.Num())
	{
		DefaultRenderingQualityProfiles[InIndex] = InProfile;
	}
	else
	{
		UserRenderingQualityProfiles[GetUserRenderingQualityProfileIndex(InIndex)] = InProfile;
	}
}

void UMetaHumanCharacterEditorSettings::AddUserRenderingQualityProfile(const FMetaHumanCharacterRenderingQualityProfile& InProfile)
{
	UserRenderingQualityProfiles.Add(InProfile);
}

bool UMetaHumanCharacterEditorSettings::RemoveUserRenderingQualityProfile(const int32 InIndex)
{
	if (!UserRenderingQualityProfiles.IsValidIndex(InIndex))
	{
		return false;
	}

	UserRenderingQualityProfiles.RemoveAt(InIndex);
	return true;
}

int32 UMetaHumanCharacterEditorSettings::GetUserRenderingQualityProfileIndex(const int32 InCombinedIndex) const
{
	const int32 UserIndex = InCombinedIndex - DefaultRenderingQualityProfiles.Num();
	return UserIndex >= 0 ? UserIndex : INDEX_NONE;
}

bool UMetaHumanCharacterEditorSettings::IsValidRenderingQualityProfileIndex(const int32 InIndex) const
{
	return InIndex >= 0 && InIndex < GetAllRenderingQualityProfilesNum();
}

void UMetaHumanCharacterEditorSettings::PreEditChange(FProperty* InPropertyAboutToChange)
{
	Super::PreEditChange(InPropertyAboutToChange);

	if (InPropertyAboutToChange && InPropertyAboutToChange->GetName() == GET_MEMBER_NAME_CHECKED(ThisClass, bUseVirtualTextures))
	{
		bPreEditChangeUseVirtualTextures = bUseVirtualTextures;
	}
}

void UMetaHumanCharacterEditorSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName PropertyName = InPropertyChangedEvent.GetPropertyName();
	const FName MemberPropertyName = InPropertyChangedEvent.GetMemberPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, MigratedPackagePath))
	{
		ObjectTools::SanitizeInvalidCharsInline(MigratedPackagePath.Path, INVALID_LONGPACKAGE_CHARACTERS);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, MigratedNamePrefix))
	{
		ObjectTools::SanitizeInvalidCharsInline(MigratedNamePrefix, INVALID_LONGPACKAGE_CHARACTERS);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, MigratedNameSuffix))
	{
		ObjectTools::SanitizeInvalidCharsInline(MigratedNameSuffix, INVALID_LONGPACKAGE_CHARACTERS);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bEnableExperimentalWorkflows))
	{
		OnExperimentalAssemblyOptionsStateChanged.ExecuteIfBound();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, WardrobePaths)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, WardrobePaths))
	{
		ObjectTools::SanitizeInvalidCharsInline(MigratedPackagePath.Path, INVALID_LONGPACKAGE_CHARACTERS);
		OnWardrobePathsChanged.Broadcast();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, PresetsDirectories)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, PresetsDirectories))
	{
		for (FDirectoryPath& PresetDirectory : PresetsDirectories)
		{
			ObjectTools::SanitizeInvalidCharsInline(PresetDirectory.Path, INVALID_LONGPACKAGE_CHARACTERS);
		}

		OnPresetsDirectoriesChanged.ExecuteIfBound();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bUseVirtualTextures))
	{
		TArray<UMetaHumanCharacter*> OpenCharacters;
		if (!UE::MetaHuman::Private::CanUpdateVirtualTextureSupport(OpenCharacters))
		{
			// Revert back to the value from PreEditChange
			bUseVirtualTextures = bPreEditChangeUseVirtualTextures;
		}
		else if (!OpenCharacters.IsEmpty())
		{
			UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
			for (UMetaHumanCharacter* Character : OpenCharacters)
			{
				AssetEditorSubsystem->CloseAllEditorsForAsset(Character);
			}
			for (UMetaHumanCharacter* Character : OpenCharacters)
			{
				AssetEditorSubsystem->OpenEditorForAsset(Character);
			}
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CustomLightPresets)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CustomLightPresets))
	{
		TMap<FString, TSoftObjectPtr<UWorld>> UpdatedCustomLightPresets;
		for (auto It = CustomLightPresets.CreateIterator(); It; ++It)
		{
			if (!It->Value.IsNull() && It->Key.TrimStartAndEnd().IsEmpty())
			{
				const FString UniqueKey = MakeUniqueKey(It->Value.GetAssetName(), [this, &UpdatedCustomLightPresets](const FString& Key)
				{
					return CustomLightPresets.Contains(Key) || UpdatedCustomLightPresets.Contains(Key);
				});
				UpdatedCustomLightPresets.Add(UniqueKey, MoveTemp(It->Value));
				ShowInvalidOperationError(LOCTEXT("EmptyStringKey", "Empty Key Value is not allowed"));
			}
			else
			{
				UpdatedCustomLightPresets.Add(It->Key, MoveTemp(It->Value));
			}
		}

		CustomLightPresets = MoveTemp(UpdatedCustomLightPresets);
		OnCustomLightPresetsChanged.Broadcast();
	}
}

void UMetaHumanCharacterEditorSettings::PostTransacted(const FTransactionObjectEvent& InTransactionEvent)
{
	Super::PostTransacted(InTransactionEvent);

	if (InTransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo)
	{
		TArray<FName> PropertiesChanged = InTransactionEvent.GetChangedProperties();

		if (PropertiesChanged.Contains(GET_MEMBER_NAME_CHECKED(ThisClass, WardrobePaths)))
		{
			OnWardrobePathsChanged.Broadcast();
		}
	}
}

bool UMetaHumanCharacterEditorSettings::CanEditChange(const FProperty* InProperty) const
{
	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(ThisClass, bUseVirtualTextures))
	{
		static const auto* AllowStaticLightingCVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.AllowStaticLighting"));
		const bool bStaticLightingAllowed = AllowStaticLightingCVar && AllowStaticLightingCVar->GetValueOnGameThread() != 0;
		return UTexture::IsVirtualTexturingEnabled() && !bStaticLightingAllowed;
	}

	return Super::CanEditChange(InProperty);
}

FText UMetaHumanCharacterEditorSettings::GetSectionText() const
{
	return LOCTEXT("MetaHumanCharacterEditorSettingsName", "MetaHuman Character");
}

FText UMetaHumanCharacterEditorSettings::GetSectionDescription() const
{
	return LOCTEXT("MetaHumanCharacterEditorSettingsDescription", "Configure the MetaHuman Character Editor plugin");
}

const bool UMetaHumanCharacterEditorSettings::ShouldUseVirtualTextures() const
{
	ITargetPlatformManagerModule& TargetPlatformManagerModule = GetTargetPlatformManagerRef();

	const TArray<ITargetPlatform*>& TargetPlatforms = TargetPlatformManagerModule.GetActiveTargetPlatforms();
	const bool bAllEnabledPlatformsSupportVTs = Algo::AllOf(TargetPlatforms, UTexture::IsVirtualTexturingEnabled);

	// Static lighting adds extra SRVs that push VT-enabled skin materials over the shader resource limit
	static const auto* AllowStaticLightingCVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.AllowStaticLighting"));
	const bool bStaticLightingAllowed = AllowStaticLightingCVar && AllowStaticLightingCVar->GetValueOnGameThread() != 0;

	return bAllEnabledPlatformsSupportVTs && bUseVirtualTextures && !bStaticLightingAllowed;
}

FString UMetaHumanCharacterEditorSettings::MakeUniqueKey(const FString& InDesiredKey, TFunctionRef<bool(const FString&)> KeyExists)
{
	if (!KeyExists(InDesiredKey))
	{
		return InDesiredKey;
	}

	int32 Suffix = 1;
	FString UniqueKey;
	do
	{
		UniqueKey = FString::Printf(TEXT("%s_%d"), *InDesiredKey, Suffix++);
	}
	while (KeyExists(UniqueKey));

	return UniqueKey;
}

bool UMetaHumanCharacterEditorSettings::CustomLightPresetAssetsFilter(const FAssetData& AssetData)
{
	return AssetData.PackagePath.ToString().StartsWith(TEXT("/" UE_PLUGIN_NAME "/LightingEnvironments"));
}

void UMetaHumanCharacterEditorSettings::OnAssetRemoved(const FAssetData& InAssetData)
{
	if (InAssetData.AssetClassPath != UWorld::StaticClass()->GetClassPathName())
	{
		return;
	}
	
	for (auto It= CustomLightPresets.CreateIterator(); It; ++It)
	{
		if (It->Value.ToSoftObjectPath() == InAssetData.ToSoftObjectPath())
		{
			It.RemoveCurrent();
			SaveConfig();
			OnCustomLightPresetsChanged.Broadcast();
			break;
		}
	}
}

void UMetaHumanCharacterEditorSettings::ShowInvalidOperationError(const FText& ErrorText)
{
	if (!InvalidOperationError.IsValid())
	{
		FNotificationInfo InvalidOperation(ErrorText);
		InvalidOperation.ExpireDuration = 3.0f;
		InvalidOperationError = FSlateNotificationManager::Get().AddNotification(InvalidOperation);
	}
}

#undef LOCTEXT_NAMESPACE
