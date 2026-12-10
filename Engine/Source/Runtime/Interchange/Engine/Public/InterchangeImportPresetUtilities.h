// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterchangePipelineConfigurationBase.h"
#include "InterchangePipelineUtilities.h"

#include "Templates/Function.h"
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
		/** Root directory of the preset cache when no resolver is set, see SetPresetCacheRootDirResolver. */
		UE_API static void SetPresetCacheRootDir(const FString& PresetsRootDirectory);

		/**
		 * Resolves the root directory every time the cache directory is requested, for a root that can change
		 * during the session, e.g. the open project in UEFN.
		 * Takes precedence over SetPresetCacheRootDir.
		 * @param Resolver Returns a package path such as "/Game"; pass nullptr to go back to SetPresetCacheRootDir.
		 */
		UE_API static void SetPresetCacheRootDirResolver(TFunction<FString()> Resolver);

		UE_API static FString GetPresetCacheDir();

		/** Name of the folder holding the preset cache under its root directory. */
		UE_API static const TCHAR* GetPresetCacheFolderName();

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
		 * Fill up the default and editable arrays of soft path to preset assets associated with a given translator class
		 * and returns the DisplayName of the default preset to use.
		 * @param Translator : Translator to fill up arrays for
		 * @param DefaultPresets : Array of preset assets matching the given translator in the project settings
		 * @param EditablePresets : Array of preset assets matching the given translator not in any profile of the project settings
		 * @return the DisplayName of the preset asset to use by default for the given translator class.
		 * @note : DefaultPresets and EditablePresets only contain asset which:
		 *             - Import type matches the specified type of import, EImportPresetType
		 *             - Translator's class is either UInterchangeTranslatorBase or a child of TranslatorClass
		 * @note : Using the AssetRegistry to fill up EditablePresets
		 */
		UE_API static FString GetPresetAssetsForTranslator(const UInterchangeTranslatorBase& Translator, bool bIsSceneImport, TArray<FAssetData>& DefaultPresets, TArray<FAssetData>& EditablePresets);

		/** The following functions are helpers to allow the transition from UInterchangeProjectSettings
		 * to UInterchangePresetProjectSettings and should be removed once the latter takes precedence
		 */
		UE_API static bool IsImportPresetEnable();
		UE_API static TSoftClassPtr<UInterchangePipelineConfigurationBase> GetImportDialogClass(bool bImportScene);
		UE_API static TSoftClassPtr<UInterchangeFilePickerBase> GetFilePickerClass();
		UE_API static TSoftClassPtr <UInterchangePipelineBase> GetGenericPipelineClass();
		UE_API static const FSoftObjectPath& GetConverterDefaultPipeline();
		UE_API static bool GetStaticMeshUseSmoothEdgesIfSmoothingInformationIsMissing();
		/***/

	private:
		/** Used when Preset assets can be saved but not displayed to users */
		inline static FString PresetCacheRootDir{ TEXT("/Game") };
		inline static TFunction<FString()> PresetCacheRootDirResolver;
	};
}

#undef UE_API