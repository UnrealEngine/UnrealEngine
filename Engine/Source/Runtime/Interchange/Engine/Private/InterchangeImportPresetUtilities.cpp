// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeImportPresetUtilities.h"

#include "InterchangeEngineLogPrivate.h"
#include "InterchangeImportPresetAsset.h"
#include "InterchangePipelineConfigurationBase.h"
#include "InterchangePipelineBase.h"
#include "InterchangeProjectSettings.h"
#include "InterchangePresetProjectSettings.h"
#include "InterchangePythonPipelineBase.h"
#include "InterchangeTranslatorBase.h"

#include "Algo/Reverse.h"
#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "JsonObjectConverter.h"

static const TCHAR* PipelinePropsKey = TEXT("PipelineProps");
static const TCHAR* TranslatorSettingsPropsKey = TEXT("TranslatorSettingsProps");

namespace UE::Interchange
{
	namespace Internal
	{
		bool ToString(const UObject& Object, const TCHAR* PropertiesKey, FString& JsonString)
		{
			bool bResult = false;

			TSharedRef<FJsonObject> RootObject = MakeShareable(new FJsonObject);
			TSharedRef<FJsonObject> PipelinePropertiesObject = MakeShareable(new FJsonObject);
			if (FJsonObjectConverter::UStructToJsonObject(Object.GetClass(), &Object, PipelinePropertiesObject, 0, 0))
			{
				RootObject->SetField(PropertiesKey, MakeShareable(new FJsonValueObject(PipelinePropertiesObject)));

				// Serialize to the JSON string
				TSharedRef<TJsonWriter<> > JsonWriter = TJsonWriterFactory<>::Create(&JsonString, 0);
				bResult = FJsonSerializer::Serialize(RootObject, JsonWriter);
				bResult &= !JsonString.IsEmpty();
			}

			return bResult;
		}
		
		bool FromString(const FString& String, const TCHAR* PropertiesKey, UObject& Object)
		{
			TSharedPtr<FJsonObject> RootObject;
			TSharedRef< TJsonReader<> > JsonReader = TJsonReaderFactory<>::Create(String);
			if (FJsonSerializer::Deserialize(JsonReader, RootObject))
			{
				const TSharedPtr<FJsonObject>* Properties = nullptr;
				if (RootObject->TryGetObjectField(PropertiesKey, Properties) && Properties && Properties->IsValid())
				{
					if (FJsonObjectConverter::JsonObjectToUStruct(Properties->ToSharedRef(), Object.GetClass(), &Object, 0, 0))
					{
						return true;
					}
				}
			}

			return false;
		}

		bool ComparePipelineBaseObjects(
			const UInterchangePipelineBase* OldPipeline,
			const UInterchangePipelineBase* NewPipeline)
		{
			if (!OldPipeline && !NewPipeline)
			{
				return false;
			}

			if (!OldPipeline && NewPipeline)
			{
				return true;
			}

			if (OldPipeline && !NewPipeline)
			{
				return true;
			}

			if (OldPipeline->GetClass() != NewPipeline->GetClass())
			{
				return true;
			}

			FString OldPipelineJSON, NewPipelineJSON;
			if (!Internal::ToString(*OldPipeline, PipelinePropsKey, OldPipelineJSON))
			{
				return false;
			}

			if (!Internal::ToString(*NewPipeline, PipelinePropsKey, NewPipelineJSON))
			{
				return false;
			}

			return !OldPipelineJSON.Equals(NewPipelineJSON);
		}
	}

	void FPresetAssetUtilities::SetPresetCacheRootDir(const FString& InPresetCacheRootDir)
	{
		PresetCacheRootDir = InPresetCacheRootDir;
	}

	void FPresetAssetUtilities::SetPresetCacheRootDirResolver(TFunction<FString()> InResolver)
	{
		PresetCacheRootDirResolver = MoveTemp(InResolver);
	}

	FString FPresetAssetUtilities::GetPresetCacheDir()
	{
		const FString RootDir = PresetCacheRootDirResolver ? PresetCacheRootDirResolver() : PresetCacheRootDir;
		return RootDir / GetPresetCacheFolderName();
	}

	const TCHAR* FPresetAssetUtilities::GetPresetCacheFolderName()
	{
		return TEXT("__InterchangePresets__");
	}

	bool FPresetAssetUtilities::TranslatorSettingsToString(const UInterchangeTranslatorSettings& TranslatorSettings, FString& JsonString)
	{
		if (Internal::ToString(TranslatorSettings, TranslatorSettingsPropsKey, JsonString))
		{
			return true;
		}

		UE_LOGF(LogInterchangeEngine, Error, "FPresetAssetUtilities::TranslatorSettingsToString failed to convert translator settings to string");
		return false;
	}

	bool FPresetAssetUtilities::TranslatorSettingsFromString(const FString& JsonString, UInterchangeTranslatorSettings& TranslatorSettings)
	{
		if (Internal::FromString(JsonString, TranslatorSettingsPropsKey, TranslatorSettings))
		{
			return true;
		}

		UE_LOGF(LogInterchangeEngine, Error, "FPresetAssetUtilities::TranslatorSettingsFromString failed to restore translator settings from string");
		return false;
	}

	UObject* FPresetAssetUtilities::PipelineFromString(const FString& String, UClass* Class, UObject* Owner)
	{
		if (FInterchangePipelineUtilities::IsAnInterchangePipelineClass(Class))
		{
			if (UObject* PipelineObject = NewObject<UObject>(Owner ? Owner : GetTransientPackageAsObject(), Class))
			{
				if (PipelineFromString(String, PipelineObject))
				{
					return PipelineObject;
				}

				PipelineObject->MarkAsGarbage();
			}
		}

		return nullptr;
	}

	bool FPresetAssetUtilities::PipelineFromString(const FString& String, UObject* PipelineObject)
	{
		if (FInterchangePipelineUtilities::IsAnInterchangePipeline(PipelineObject))
		{
			if (Internal::FromString(String, PipelinePropsKey, *PipelineObject))
			{
				if (UInterchangePipelineBase* PipelineBase = Cast<UInterchangePipelineBase>(PipelineObject))
				{
					PipelineBase->UpdateWeakObjectPtrs();
				}
				else if (UInterchangePythonPipelineAsset* PythonAsset = Cast<UInterchangePythonPipelineAsset>(PipelineObject))
				{
					PythonAsset->GeneratePipeline();
				}

				return true;
			}

			UE_LOGF(LogInterchangeEngine, Error, "FPresetAssetUtilities::PipelineFromString failed to restore pipeline object from string");
		}

		return false;
	}

	bool FPresetAssetUtilities::PipelineToString(const UObject* PipelineObject, FString& JsonString)
	{
		if (FInterchangePipelineUtilities::IsAnInterchangePipeline(PipelineObject))
		{
			if (Internal::ToString(*PipelineObject, PipelinePropsKey, JsonString))
			{
				return true;
			}

			UE_LOGF(LogInterchangeEngine, Error, "FPresetAssetUtilities::PipelineToString failed to convert pipeline object to string");
		}

		return false;
	}

	bool FPresetAssetUtilities::CompareTranslatorSettings(
		const UInterchangeTranslatorSettings* OldSettings,
		const UInterchangeTranslatorSettings* NewSettings)
	{
		if (!OldSettings && !NewSettings)
		{
			return false;
		}

		if (!OldSettings && NewSettings)
		{
			return true;
		}

		if (OldSettings && !NewSettings)
		{
			return true;
		}

		if (OldSettings->GetClass() != NewSettings->GetClass())
		{
			return true;
		}

		FString OldTranslatorSettingsJSON, NewTranslatorSettingsJSON;
		if (!Internal::ToString(*OldSettings, TranslatorSettingsPropsKey, OldTranslatorSettingsJSON))
		{
			return false;
		}

		if (!Internal::ToString(*NewSettings, TranslatorSettingsPropsKey, NewTranslatorSettingsJSON))
		{
			return false;
		}

		return !OldTranslatorSettingsJSON.Equals(NewTranslatorSettingsJSON);
	}

	bool FPresetAssetUtilities::ComparePipelineObjects( const UObject* OldPipeline, const UObject* NewPipeline)
	{
		if (!OldPipeline && !NewPipeline)
		{
			return false;
		}

		if (!OldPipeline && NewPipeline)
		{
			return true;
		}

		if (OldPipeline && !NewPipeline)
		{
			return true;
		}

		if (OldPipeline->GetClass() != NewPipeline->GetClass())
		{
			return true;
		}

		const UInterchangePipelineBase* OldPipelineBase = FInterchangePipelineUtilities::GetPipelineBase(OldPipeline);
		const UInterchangePipelineBase* NewPipelineBase = FInterchangePipelineUtilities::GetPipelineBase(NewPipeline);

		return Internal::ComparePipelineBaseObjects(OldPipelineBase, NewPipelineBase);
	}

	bool FPresetAssetUtilities::IsImportPresetEnable()
	{
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Interchange.FeatureFlags.ImportPreset.Enable"));
		return CVar && CVar->GetBool();
	}

	TSoftClassPtr<UInterchangePipelineConfigurationBase> FPresetAssetUtilities::GetImportDialogClass(bool bImportScene)
	{
		TSoftClassPtr<UInterchangePipelineConfigurationBase> ImportDialogClass;
		if (IsImportPresetEnable())
		{
			const UInterchangePresetProjectSettings* PresetProjectSettings = GetDefault<UInterchangePresetProjectSettings>();
			ImportDialogClass = bImportScene ? PresetProjectSettings->SceneImportDialogClass : PresetProjectSettings->AssetImportDialogClass;
		}
		else
		{
			ImportDialogClass = FInterchangeProjectSettingsUtils::GetDefaultImportSettings(bImportScene).ImportDialogClass;
		}

		return ImportDialogClass;
	}

	TSoftClassPtr<UInterchangeFilePickerBase> FPresetAssetUtilities::GetFilePickerClass()
	{
		return IsImportPresetEnable() ?
			GetDefault<UInterchangePresetProjectSettings>()->FilePickerClass :
			GetDefault<UInterchangeProjectSettings>()->FilePickerClass;
	}

	TSoftClassPtr<UInterchangePipelineBase> FPresetAssetUtilities::GetGenericPipelineClass()
	{
		return IsImportPresetEnable() ?
			GetDefault<UInterchangePresetProjectSettings>()->GenericPipelineClass:
			GetDefault<UInterchangeProjectSettings>()->GenericPipelineClass;
	}

	const FSoftObjectPath& FPresetAssetUtilities::GetConverterDefaultPipeline()
	{
		return IsImportPresetEnable() ?
			GetDefault<UInterchangePresetProjectSettings>()->ConverterDefaultPipeline:
			GetDefault<UInterchangeProjectSettings>()->ConverterDefaultPipeline;
	}

	bool FPresetAssetUtilities::GetStaticMeshUseSmoothEdgesIfSmoothingInformationIsMissing()
	{
		return IsImportPresetEnable() ?
			GetDefault<UInterchangePresetProjectSettings>()->bStaticMeshUseSmoothEdgesIfSmoothingInformationIsMissing:
			GetDefault<UInterchangeProjectSettings>()->bStaticMeshUseSmoothEdgesIfSmoothingInformationIsMissing;
	}
	
	FString FPresetAssetUtilities::GetPresetAssetsForTranslator(const UInterchangeTranslatorBase& Translator, bool bIsSceneImport, TArray<FAssetData>& DefaultPresets, TArray<FAssetData>& EditablePresets)
	{
		using namespace UE::Interchange::PresetAsset;

		UClass* TranslatorClass = Translator.GetClass();

		const UClass* TranslatorBaseClass = UInterchangeTranslatorBase::StaticClass();
		const EImportPresetType DesiredImportType = bIsSceneImport ? EImportPresetType::LevelImport : EImportPresetType::AssetImport;
		const EInterchangeTranslatorAssetType SupportedAssetTypes = TranslatorClass->GetDefaultObject<UInterchangeTranslatorBase>()->GetSupportedAssetTypes();

		// Check whether preset asset's translator class is either UInterchangeTranslatorBase or a child of the input translator class
		auto MatchesTranslatorClassCriteria = [TranslatorBaseClass, TranslatorClass](const FAssetData& AssetData, bool& bIsChildClass) -> bool
			{
				FString TranslatorClassPath = AssetData.GetTagValueRef<FString>(FRegistryTags::TranslatorClassTag);

				const UClass* Class = FSoftClassPath(TranslatorClassPath).TryLoadClass<UInterchangeTranslatorBase>();
				if (Class && (Class == TranslatorBaseClass || Class->IsChildOf(TranslatorClass)))
				{
					bIsChildClass = Class->IsChildOf(TranslatorClass);
					return true;
				}

				return false;
			};

		// Check whether the preset asset's import type matches the desired one
		auto MatchesImportTypeCriteria = [&DesiredImportType](const FAssetData& AssetData) -> bool
			{
				int32 ImportTypeAsInt = AssetData.GetTagValueRef<int32>(FRegistryTags::ImportTypeTag);

				const EImportPresetType AssetImportType = static_cast<EImportPresetType>(ImportTypeAsInt);
				return EnumHasAnyFlags(AssetImportType, DesiredImportType);
			};

		TSet<FSoftObjectPath> ProjectPresetSet;
		FAssetData SelectedPresetAsset;
		// A preset made for the input translator (or a child of it) must win over any generic UInterchangeTranslatorBase preset,
		// even one tagged with an asset type the translator supports
		bool bSelectedPresetMatchesTranslatorClass = false;

		auto IterateFunc = [&](const FAssetData& AssetData, bool bIsUserGroupProfile) -> void
			{
				if (!AssetData.IsValid())
				{
					return;
				}

				// Record all Preset assets which are part of the project settings.
				// Those assets should not be modified from the import dialog but from the project settings panel.
				ProjectPresetSet.Add(AssetData.GetSoftObjectPath());

				// No need to pursue further if this is not the user's group profile or does not match translator class' criteria
				// Or the preset asset's class cannot be loaded or not the translator base class nor a child of the input translator class
				bool bIsChildClass = false;
				if (!bIsUserGroupProfile || !MatchesTranslatorClassCriteria(AssetData, bIsChildClass))
				{
					return;
				}

				if (MatchesImportTypeCriteria(AssetData))
				{
					// No selected preset asset yet, just set this one as the selected one
					if (!SelectedPresetAsset.IsValid())
					{
						SelectedPresetAsset = AssetData;
						bSelectedPresetMatchesTranslatorClass = bIsChildClass;
					}
					// The preset asset's translator class is a child of the input translator's class, replace the last selected one
					else if (bIsChildClass)
					{
						DefaultPresets.Add(SelectedPresetAsset);
						SelectedPresetAsset = AssetData;
						bSelectedPresetMatchesTranslatorClass = true;
					}
					else if (bSelectedPresetMatchesTranslatorClass)
					{
						DefaultPresets.Add(AssetData);
					}
					else
					{
						// Find the best match based on asset types supported by the translator
						int32 AssetSupportedAssetTypesAsInt = AssetData.GetTagValueRef<int32>(FRegistryTags::AssetTypeTag);
						const EInterchangeTranslatorAssetType AssetSupportedAssetType = static_cast<EInterchangeTranslatorAssetType>(AssetSupportedAssetTypesAsInt);

						if (AssetSupportedAssetType != EInterchangeTranslatorAssetType::None && (SupportedAssetTypes ^ AssetSupportedAssetType) < AssetSupportedAssetType)
						{
							DefaultPresets.Add(SelectedPresetAsset);
							SelectedPresetAsset = AssetData;
						}
						else
						{
							DefaultPresets.Add(AssetData);
						}
					}
				}
			};

		const UInterchangePresetProjectSettings* PresetProjectSettings = GetDefault<UInterchangePresetProjectSettings>();
		PresetProjectSettings->IteratePresetAssets(DesiredImportType, IterateFunc);
		
		FString DefaultPresetDisplayName;
		if (SelectedPresetAsset.IsValid())
		{
			DefaultPresets.Add(SelectedPresetAsset);
			DefaultPresetDisplayName = SelectedPresetAsset.GetTagValueRef<FString>(FRegistryTags::DisplayNameTag);
			ensure(!DefaultPresetDisplayName.IsEmpty());
		}
		else
		{
			UE_LOGF(LogInterchangeEngine, Warning, "FPresetAssetUtilities::GetPresetAssetsForTranslator : No selected default preset. Check user's profile");
		}

		if (DefaultPresets.IsEmpty())
		{
			UE_LOGF(LogInterchangeEngine, Warning, "FPresetAssetUtilities::GetPresetAssetsForTranslator : No default preset found. Check user's profile");
		}
		else
		{
			// Make sure the best-matching preset is first
			Algo::Reverse(DefaultPresets);
		}

		// Collect the Preset assets editable from the import dialog.
		{
			FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked< FAssetRegistryModule >(FName("AssetRegistry"));
			IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

			FARFilter Filter;
			Filter.ClassPaths.Add(UInterchangeImportPresetAsset::StaticClass()->GetClassPathName());
			Filter.bRecursiveClasses = true;
			Filter.bRecursivePaths = true;

			TArray<FAssetData> AssetList;
			AssetRegistry.GetAssets(Filter, AssetList);

			EditablePresets.Reset();
			for (const FAssetData& AssetData : AssetList)
			{
				if (!AssetData.IsValid() || ProjectPresetSet.Contains(AssetData.GetSoftObjectPath()))
				{
					continue;
				}

				bool bIsChildClass = false;
				if (MatchesTranslatorClassCriteria(AssetData, bIsChildClass) && MatchesImportTypeCriteria(AssetData))
				{
					EditablePresets.Add(AssetData);
				}
			}
		}

		return DefaultPresetDisplayName;
	}
}

