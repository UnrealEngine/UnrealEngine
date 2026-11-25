// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeImportDialogSettingsCache.h"

#include "InterchangeImportPresetAsset.h"
#include "InterchangeImportPresetUtilities.h"
#include "InterchangePipelineBase.h"
#include "InterchangeTranslatorBase.h"

#include "Containers/StringConv.h"
#include "CoreGlobals.h"
#include "Hash/xxhash.h"
#include "Misc/Base64.h"
#include "Misc/Char.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FeedbackContext.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/SoftObjectPath.h"

namespace UE::Interchange::ImportDialog::Private
{
	constexpr const TCHAR* TranslatorSettingsKey = TEXT("TranslatorSettings");
	constexpr const TCHAR* PipelineKeyPrefix = TEXT("Pipeline__");
	constexpr const TCHAR* BuildSettingsKey = TEXT("BuildSettings");

	constexpr const TCHAR* BuildSettingsSeparator = TEXT(" ");

	FString GetConfigFilename()
	{
		return UInterchangePipelineBase::GetDefaultConfigFileName();
	}

	FString SanitizeForConfig(const FString& Name)
	{
		FString Result = Name;
		for (TCHAR& Character : Result)
		{
			if (!FChar::IsAlnum(Character))
			{
				Character = TEXT('_');
			}
		}

		return Result;
	}

	// Ensure we don't sanitize two Presets with the same Name
	// For example "My Preset" and "My-Preset" would be sanitized the same way
	FString GetSectionName(const UInterchangeImportPresetAsset& PresetAsset, const FSoftObjectPath& SourcePresetPath)
	{
		const FString TranslatorName = SanitizeForConfig(PresetAsset.GetTranslatorClassPath().GetAssetName());
		const FString PresetName = SanitizeForConfig(PresetAsset.DisplayName.ToString());

		const FString SourcePathString = SourcePresetPath.ToString();
		const FTCHARToUTF8 Utf8SourcePath(*SourcePathString);
		const uint64 SourcePathHash = FXxHash64::HashBuffer(Utf8SourcePath.Get(), Utf8SourcePath.Length()).Hash;

		// Pad the the hash to 16 hex digits
		return FString::Printf(TEXT("Interchange_ImportDialog_Preset__%s__%s__%016llX"), *TranslatorName, *PresetName, SourcePathHash);
	}

	FString GetPipelineKey(const UObject& Pipeline, int32 StackIndex)
	{
		return FString::Printf(TEXT("%s%d__%s"), PipelineKeyPrefix, StackIndex, *SanitizeForConfig(Pipeline.GetClass()->GetName()));
	}

	FString EncodeValue(const FString& Value)
	{
		const FTCHARToUTF8 Utf8Value(*Value);
		return FBase64::Encode(reinterpret_cast<const uint8*>(Utf8Value.Get()), static_cast<uint32>(Utf8Value.Length()));
	}

	bool DecodeValue(const FString& EncodedValue, FString& OutValue)
	{
		TArray<uint8> Utf8Bytes;
		if (!FBase64::Decode(EncodedValue, Utf8Bytes))
		{
			return false;
		}

		Utf8Bytes.Add(0);
		OutValue = UTF8_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Utf8Bytes.GetData()));

		return !OutValue.IsEmpty();
	}

	bool GetCachedValue(const FString& SectionName, const FString& Key, const FString& ConfigFilename, FString& OutValue)
	{
		FString EncodedValue;
		if (!GConfig->GetString(*SectionName, *Key, EncodedValue, ConfigFilename))
		{
			return false;
		}

		return DecodeValue(EncodedValue, OutValue);
	}

	void SetCachedValue(const FString& SectionName, const FString& Key, const FString& ConfigFilename, const FString& Value)
	{
		GConfig->SetString(*SectionName, *Key, *EncodeValue(Value), ConfigFilename);
	}

	// Key by key rather than with EmptySection, which flushes on its own and deletes the file once it holds no other section
	void RemoveCachedValues(const FString& SectionName, const FString& ConfigFilename)
	{
		constexpr bool bForceSection = false;
		const FConfigSection* Section = GConfig->GetSection(*SectionName, bForceSection, ConfigFilename);
		if (Section == nullptr)
		{
			return;
		}

		// Collected before removing any of them, since removal edits the section being walked.
		TArray<FName> CachedKeys;
		CachedKeys.Reserve(Section->Num());
		for (const TPair<FName, FConfigValue>& CachedSetting : *Section)
		{
			CachedKeys.AddUnique(CachedSetting.Key);
		}

		for (const FName& CachedKey : CachedKeys)
		{
			GConfig->RemoveKeyFromSection(*SectionName, CachedKey, ConfigFilename);
		}
	}
}

void FInterchangeImportDialogSettingsCache::Save(const FSoftObjectPath& SourcePresetPath, const UInterchangeImportPresetAsset& PresetAsset, const TArray<TObjectPtr<UInterchangePipelineBase>>& Pipelines)
{
	using namespace UE::Interchange;
	using namespace UE::Interchange::ImportDialog::Private;

	const FString ConfigFilename = GetConfigFilename();
	const FString SectionName = GetSectionName(PresetAsset, SourcePresetPath);

	// Starts from an empty section, so that a value this Save fails to write, or a pipeline no longer in the stack,
	// does not leave an older value behind for Restore to apply
	RemoveCachedValues(SectionName, ConfigFilename);

	if (const UInterchangeTranslatorSettings* TranslatorSettings = PresetAsset.GetTranslatorSettings())
	{
		FString TranslatorSettingsString;
		if (FPresetAssetUtilities::TranslatorSettingsToString(*TranslatorSettings, TranslatorSettingsString))
		{
			SetCachedValue(SectionName, TranslatorSettingsKey, ConfigFilename, TranslatorSettingsString);
		}
	}

	for (int32 StackIndex = 0; const TObjectPtr<UInterchangePipelineBase>& Pipeline : Pipelines)
	{
		FString PipelineString;
		if (Pipeline && FPresetAssetUtilities::PipelineToString(Pipeline.Get(), PipelineString))
		{
			SetCachedValue(SectionName, GetPipelineKey(*Pipeline, StackIndex), ConfigFilename, PipelineString);
		}
		++StackIndex;
	}

	TArray<UClass*> ClassesWithBuildSettings;
	PresetAsset.GetClassesWithBuildSettings(ClassesWithBuildSettings);

	TArray<FString> CachedBuildSettings;
	CachedBuildSettings.Reserve(ClassesWithBuildSettings.Num());
	for (UClass* AssetClass : ClassesWithBuildSettings)
	{
		FInstancedStruct AssetBuildSettings;
		if (AssetClass == nullptr || !PresetAsset.GetBuildSettings(AssetClass, AssetBuildSettings) || !AssetBuildSettings.IsValid())
		{
			continue;
		}

		FString BuildSettingsString;
		if (AssetBuildSettings.ExportTextItem(BuildSettingsString, FInstancedStruct(), nullptr, PPF_None, nullptr))
		{
			CachedBuildSettings.Add(FSoftClassPath(AssetClass).ToString() + BuildSettingsSeparator + EncodeValue(BuildSettingsString));
		}
	}

	GConfig->SetArray(*SectionName, BuildSettingsKey, CachedBuildSettings, ConfigFilename);

	// Written out now rather than at editor shutdown, so that the settings survive a crash between imports.
	GConfig->Flush(/*bRemoveFromCache*/false, ConfigFilename);
}

bool FInterchangeImportDialogSettingsCache::Restore(const FSoftObjectPath& SourcePresetPath, UInterchangeImportPresetAsset& PresetAsset, const TArray<TObjectPtr<UInterchangePipelineBase>>& Pipelines)
{
	using namespace UE::Interchange;
	using namespace UE::Interchange::ImportDialog::Private;

	const FString ConfigFilename = GetConfigFilename();
	const FString SectionName = GetSectionName(PresetAsset, SourcePresetPath);

	constexpr bool bForceSection = false;
	if (GConfig->GetSection(*SectionName, bForceSection, ConfigFilename) == nullptr)
	{
		return false;
	}

	bool bRestoredAnySetting = false;
	FString CachedValue;
	//Save runs on every close, Cancel included, an unchanged preset would open as "modified" on every open after the first one
	FString CurrentValue;

	if (UInterchangeTranslatorSettings* TranslatorSettings = PresetAsset.GetTranslatorSettings())
	{
		if (GetCachedValue(SectionName, TranslatorSettingsKey, ConfigFilename, CachedValue))
		{
			if (!FPresetAssetUtilities::TranslatorSettingsToString(*TranslatorSettings, CurrentValue) || CurrentValue != CachedValue)
			{
				bRestoredAnySetting |= FPresetAssetUtilities::TranslatorSettingsFromString(CachedValue, *TranslatorSettings);
			}
		}
	}

	for (int32 StackIndex = 0; const TObjectPtr<UInterchangePipelineBase>& Pipeline : Pipelines)
	{
		if (Pipeline && GetCachedValue(SectionName, GetPipelineKey(*Pipeline, StackIndex), ConfigFilename, CachedValue))
		{
			if (!FPresetAssetUtilities::PipelineToString(Pipeline.Get(), CurrentValue) || CurrentValue != CachedValue)
			{
				bRestoredAnySetting |= FPresetAssetUtilities::PipelineFromString(CachedValue, Pipeline.Get());
			}
		}
		++StackIndex;
	}

	TArray<FString> CachedBuildSettings;
	GConfig->GetArray(*SectionName, BuildSettingsKey, CachedBuildSettings, ConfigFilename);
	for (const FString& CachedBuildSetting : CachedBuildSettings)
	{
		FString ClassPathString;
		FString EncodedBuildSettings;
		if (!CachedBuildSetting.Split(BuildSettingsSeparator, &ClassPathString, &EncodedBuildSettings))
		{
			continue;
		}

		UClass* AssetClass = FSoftClassPath(ClassPathString).TryLoadClass<UObject>();
		if (AssetClass == nullptr || !DecodeValue(EncodedBuildSettings, CachedValue))
		{
			continue;
		}

		FInstancedStruct AssetBuildSettings;
		const TCHAR* Buffer = *CachedValue;
		if (AssetBuildSettings.ImportTextItem(Buffer, PPF_None, nullptr, GWarn) && AssetBuildSettings.IsValid())
		{
			FInstancedStruct CurrentBuildSettings;
			if (!PresetAsset.GetBuildSettings(AssetClass, CurrentBuildSettings) || CurrentBuildSettings != AssetBuildSettings)
			{
				bRestoredAnySetting |= PresetAsset.SetBuildSettings(AssetClass, AssetBuildSettings);
			}
		}
	}

	return bRestoredAnySetting;
}

void FInterchangeImportDialogSettingsCache::Clear(const FSoftObjectPath& SourcePresetPath, const UInterchangeImportPresetAsset& PresetAsset)
{
	using namespace UE::Interchange::ImportDialog::Private;

	const FString ConfigFilename = GetConfigFilename();
	const FString SectionName = GetSectionName(PresetAsset, SourcePresetPath);

	RemoveCachedValues(SectionName, ConfigFilename);

	constexpr bool bRemoveFromCache = false;
	GConfig->Flush(bRemoveFromCache, ConfigFilename);
}
