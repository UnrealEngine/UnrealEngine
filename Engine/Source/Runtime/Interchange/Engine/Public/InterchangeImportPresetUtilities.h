// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangePipelineConfigurationBase.h"
#include "InterchangePipelineUtilities.h"

#include "UObject/SoftObjectPath.h"

#define UE_API INTERCHANGEENGINE_API

class UInterchangeFilePickerBase;
class UInterchangePipelineBase;
class UInterchangeTranslatorBase;
class UInterchangeTranslatorSettings;
struct FAssetData;

namespace UE::Interchange
{
	class FPresetAssetUtilities
	{
	public:
		UE_API static void SetPresetCacheRootDir(const FString& PresetsRootDirectory);
		UE_API static FString GetPresetCacheDir();

		UE_API static bool TranslatorSettingsToString(const UInterchangeTranslatorSettings& TranslatorSettings, FString& String);

		UE_API static bool TranslatorSettingsFromString(const FString& String, UInterchangeTranslatorSettings& TranslatorSettings);

		/**
		 * Compare UInterchangeTranslatorSettings's priorities using string returned by TranslatorSettingsToString
		 * @return true is the two objects differ, false otherwise.
		 */
		UE_API static bool CompareTranslatorSettings(const UInterchangeTranslatorSettings* OldSettings, const UInterchangeTranslatorSettings* NewSettings);

		static UObject* PipelineFromString(const FString& String, const FSoftClassPath& ClassPath, UObject* Owner = nullptr)
		{
			return PipelineFromString(String, FInterchangePipelineUtilities::GetPipelineClassFromPath(ClassPath), Owner);
		}

		UE_API static UObject* PipelineFromString(const FString& String, UClass* Class, UObject* Owner = nullptr);

		UE_API static bool PipelineFromString(const FString& String, UObject* PipelineObject);

		UE_API static bool PipelineToString(const UObject* PipelineObject, FString& String);

		/**
		 * Compare UInterchangePipelineBase's priorities using string returned by PipelineToString
		 * @return true is the two objects differ, false otherwise.
		 */
		UE_API static bool ComparePipelineObjects(const UObject* OldPipeline, const UObject* NewPipeline);

		/**
		 * Returns the set of soft path to the preset assets associated with a given translator.
		 * @param Translator : Translator to use
		 * @param DefaultPresets : Set of preset assets matching the given translator in the project settings
		 * @param EditablePresets : Set of preset assets matching the given translator not in the project settings
		 * @return the DisplayName of the default preset asset to use by default for the given translator.
		 */
		UE_API static FString GetPresetAssetsFromTranslator(const UInterchangeTranslatorBase& Translator, bool bIsSceneImport, TArray<FAssetData>& DefaultPresets, TArray<FAssetData>& EditablePresets);

		/** The following functions are here to allow the transition from UInterchangeProjectSettings to UInterchangePresetProjectSettings and should be removed once the latter takes precedence */
		UE_API static bool IsImportPresetEnable();
		UE_API static TSoftClassPtr<UInterchangePipelineConfigurationBase> GetImportDialogClass(bool bImportScene);
		UE_API static TSoftClassPtr<UInterchangeFilePickerBase> GetFilePickerClass();
		UE_API static TSoftClassPtr <UInterchangePipelineBase> GetGenericPipelineClass();
		UE_API static const FSoftObjectPath& GetConverterDefaultPipeline();
		UE_API static bool GetStaticMeshUseSmoothEdgesIfSmoothingInformationIsMissing();
		/***/

	private:
		static FString PresetCacheRootDir;
	};
}

#undef UE_API