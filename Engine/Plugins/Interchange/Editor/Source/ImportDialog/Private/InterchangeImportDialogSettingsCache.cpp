// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "Misc/ReverseIterate.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace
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

	/**
	 * Preset's properties that the dialog must not cache. Saved from a pipeline before the cache is applied and restored after it:
	 * The properties states (i.e: lock/visibility) of the pipeline and its sub-pipelines always have precedency over the cache.
	 * Saved directly from the pipeline to avoid a duplication that would otherwise resets a value or remaps an object reference.
	 */
	class FPresetPropertiesStates
	{
	public:
		explicit FPresetPropertiesStates(UInterchangePipelineBase& Pipeline) : bIsReimportContext(Pipeline.IsReimportContext())
		{
			VisitPresetStatesProperties(Pipeline, [this](UObject& Owner, const FProperty& Property)
			{
				void* Value = Property.AllocateAndInitializeValue();
				Property.CopyCompleteValue(Value, Property.ContainerPtrToValuePtr<void>(&Owner));
				SavedValues.Add({ &Property, Value });
			});
		}

		~FPresetPropertiesStates()
		{
			for (const FSavedValue& SavedValue : SavedValues)
			{
				SavedValue.Property->DestroyAndFreeValue(SavedValue.Value);
			}
		}

		UE_NONCOPYABLE(FPresetPropertiesStates);

		/**
		 * Restores the saved values on the pipeline.
		 * The states are restored before the properties they cover are looked at,
		 * so the same properties are visited during saving, unless the cache changed which sub-pipelines Pipeline holds.
		 * @return Whether every saved value was put back.
		 */
		bool Restore(UInterchangePipelineBase& Pipeline) const
		{
			int32 ValueIndex = 0;
			bool bLayoutMatches = true;
			VisitPresetStatesProperties(Pipeline, [this, &ValueIndex, &bLayoutMatches](UObject& Owner, const FProperty& Property)
			{
				if (!bLayoutMatches || !SavedValues.IsValidIndex(ValueIndex) || SavedValues[ValueIndex].Property != &Property)
				{
					bLayoutMatches = false;
					return;
				}

				Property.CopyCompleteValue(Property.ContainerPtrToValuePtr<void>(&Owner), SavedValues[ValueIndex].Value);
				++ValueIndex;
			});

			return bLayoutMatches && ValueIndex == SavedValues.Num();
		}

	private:
		struct FSavedValue
		{
			const FProperty* Property = nullptr;
			void* Value = nullptr;
		};

		void VisitPresetStatesProperties(UInterchangePipelineBase& Pipeline, TFunctionRef<void(UObject& Owner, const FProperty& Property)> Visitor) const
		{
			TArray<const UInterchangePipelineBase*> PipelineStates;
			TSet<const UObject*> VisitedObjects;
			VisitPresetStatesProperties(&Pipeline, PipelineStates, VisitedObjects, Visitor);
		}

		/** PipelineStates is the chain of pipelines from the top-level pipeline down to Object, as the states of a sub-pipeline's properties are kept by the pipelines owning it. */
		void VisitPresetStatesProperties(UObject* Object, TArray<const UInterchangePipelineBase*>& PipelineStates, TSet<const UObject*>& VisitedObjects, TFunctionRef<void(UObject& Owner, const FProperty& Property)> Visitor) const
		{
			if (!Object || VisitedObjects.Contains(Object))
			{
				return;
			}

			VisitedObjects.Add(Object);

			const FName PropertiesStatesName = UInterchangePipelineBase::GetPropertiesStatesPropertyName();

			const UInterchangePipelineBase* ObjectPipeline = Cast<UInterchangePipelineBase>(Object);
			if (ObjectPipeline)
			{
				if (const FProperty* StatesProperty = UInterchangePipelineBase::StaticClass()->FindPropertyByName(PropertiesStatesName))
				{
					Visitor(*Object, *StatesProperty);
				}
				PipelineStates.Push(ObjectPipeline);
			}

			for (TFieldIterator<FProperty> PropertyIt(Object->GetClass()); PropertyIt; ++PropertyIt)
			{
				const FProperty* Property = *PropertyIt;
				if (Property->GetFName() == PropertiesStatesName)
				{
					continue;
				}

				if (Property->HasAnyPropertyFlags(CPF_InstancedReference))
				{
					if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
					{
						VisitPresetStatesProperties(ObjectProperty->GetObjectPropertyValue_InContainer(Object), PipelineStates, VisitedObjects, Visitor);
						continue;
					}
				}

				const FName PropertyPath(Property->GetPathName());
				for (const UInterchangePipelineBase* PipelineState : ReverseIterate(PipelineStates))
				{
					if (const FInterchangePipelinePropertyStates* PropertyStates = PipelineState->GetPropertyStates(PropertyPath))
					{
						constexpr bool bIsShowEssentials = false;
						if (PropertyStates->IsPropertyLocked() || !PropertyStates->IsPropertyVisible(bIsReimportContext, bIsShowEssentials))
						{
							Visitor(*Object, *Property);
						}
						break;
					}
				}
			}

			if (ObjectPipeline)
			{
				PipelineStates.Pop();
			}
		}

	private:
		TArray<FSavedValue> SavedValues;
		bool bIsReimportContext = false;
	};
}

void FInterchangeImportDialogSettingsCache::Save(const FSoftObjectPath& SourcePresetPath, const UInterchangeImportPresetAsset& PresetAsset, const TArray<TObjectPtr<UInterchangePipelineBase>>& Pipelines)
{
	using namespace UE::Interchange;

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
			const bool bHasCurrentValue = FPresetAssetUtilities::PipelineToString(Pipeline.Get(), CurrentValue);
			if (!bHasCurrentValue || CurrentValue != CachedValue)
			{
				const FPresetPropertiesStates PresetStates(*Pipeline);

				if (FPresetAssetUtilities::PipelineFromString(CachedValue, Pipeline.Get()))
				{
					// A cache that changed the pipeline's sub-pipelines cannot be told apart from the preset's locked or hidden values, so the preset is kept as a whole
					if (!PresetStates.Restore(*Pipeline) && bHasCurrentValue)
					{
						FPresetAssetUtilities::PipelineFromString(CurrentValue, Pipeline.Get());
					}

					// The cache may only have differed in what was put back, then the preset is not modified
					FString RestoredValue;
					bRestoredAnySetting |= !bHasCurrentValue || !FPresetAssetUtilities::PipelineToString(Pipeline.Get(), RestoredValue) || RestoredValue != CurrentValue;
				}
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
	const FString ConfigFilename = GetConfigFilename();
	const FString SectionName = GetSectionName(PresetAsset, SourcePresetPath);

	RemoveCachedValues(SectionName, ConfigFilename);

	constexpr bool bRemoveFromCache = false;
	GConfig->Flush(bRemoveFromCache, ConfigFilename);
}
