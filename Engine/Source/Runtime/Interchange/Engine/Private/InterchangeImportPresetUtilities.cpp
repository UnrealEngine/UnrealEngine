// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeImportPresetUtilities.h"

#include "InterchangeEngineLogPrivate.h"
#include "InterchangeImportPresetAsset.h"
#include "InterchangePipelineConfigurationBase.h"
#include "InterchangePipelineBase.h"
#include "InterchangeProjectSettings.h"
#include "InterchangePresetProjectSettings.h"
#include "InterchangePythonPipelineBase.h"
#include "InterchangeTranslatorBase.h"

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

	FString FPresetAssetUtilities::PresetCacheRootDir("/Game");

	void FPresetAssetUtilities::SetPresetCacheRootDir(const FString& InPresetCacheRootDir)
	{
		PresetCacheRootDir = InPresetCacheRootDir;
	}

	FString FPresetAssetUtilities::GetPresetCacheDir()
	{
		static FString PresetDir("__InterchangePresets__");
		return PresetCacheRootDir / PresetDir;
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

	// #import_ui : Evaluate use of a setting for translators to list their predefined presets
	// #import_ui : Use default profile from new project settings class when available
	// #import_ui : Add support for Interchange groups/profiles
	FString FPresetAssetUtilities::GetPresetAssetsFromTranslator(const UInterchangeTranslatorBase& Translator, bool bIsSceneImport, TArray<FAssetData>& DefaultPresets, TArray<FAssetData>& EditablePresets)
	{
		using namespace UE::Interchange::PresetAsset;
		
		// Use the same technique than UInterchangeImportPresetAsset::GetAssetRegistryTags
		// to compute TCID tag
		auto GetTCID = [](UClass* TranslatorClass)
			{
				const FSoftClassPath TranslatorClassPath = FSoftClassPath::GetOrCreateIDForClass(TranslatorClass);
				return FString::Printf(TEXT("%08x"), GetTypeHash(TranslatorClassPath.GetAssetPath()));
			};

		static FString BaseTCID = UInterchangeTranslatorBase::StaticClass()->GetName();

		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked< FAssetRegistryModule >(FName("AssetRegistry"));
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		const FString TranslatorTCID = Translator.GetClass()->GetName();
		const EImportPresetType DesiredImportType = bIsSceneImport ? EImportPresetType::LevelImport : EImportPresetType::AssetImport;
		const EInterchangeTranslatorAssetType SupportedAssetTypes = Translator.GetSupportedAssetTypes();

		auto IsValidAsset = [&TranslatorTCID, &DesiredImportType](const FAssetData& AssetData)
			{
				if (AssetData.IsValid())
				{
					FString AssetTCID;
					if (ensure(AssetData.GetTagValue<FString>(FRegistryTags::TCIDTag, AssetTCID)))
					{
						const FString& DebugTCID = BaseTCID;
						if (AssetTCID == TranslatorTCID || AssetTCID == DebugTCID)
						{
							int32 ImportTypeAsInt;
							if (ensure(AssetData.GetTagValue<int32>(FRegistryTags::ImportTypeTag, ImportTypeAsInt)))
							{
								const EImportPresetType AssetImportType = static_cast<EImportPresetType>(ImportTypeAsInt);
								return EnumHasAnyFlags(AssetImportType, DesiredImportType);
							}
						}
					}
				}

				return false;
			};

		FString DefaultPresetDisplayName;
		TSet<FSoftObjectPath> DefaultPresetSet;
		{
			FARFilter Filter;
			Filter.ClassPaths.Add(UInterchangeImportPresetAsset::StaticClass()->GetClassPathName());
			Filter.PackagePaths.Add(TEXT("/Interchange/Presets"));
			Filter.bRecursiveClasses = true;
			Filter.bRecursivePaths = true;

			TArray<FAssetData> AssetList;
			AssetRegistry.GetAssets(Filter, AssetList);

			DefaultPresets.Reset();
			// Set DefaultPresetDisplayName as one of the first global preset asset
			for (const FAssetData& AssetData : AssetList)
			{
				if (IsValidAsset(AssetData))
				{
					FString AssetTCID;
					if (AssetData.GetTagValue<FString>(FRegistryTags::TCIDTag, AssetTCID) && AssetTCID == BaseTCID)
					{
						DefaultPresets.Add(AssetData);
						DefaultPresetSet.Add(AssetData.GetSoftObjectPath());
						AssetData.GetTagValue(FRegistryTags::DisplayNameTag, DefaultPresetDisplayName);
						break;
					}
					
				}
			}
			ensure(!DefaultPresetDisplayName.IsEmpty());

			for (const FAssetData& AssetData : AssetList)
			{
				if (IsValidAsset(AssetData) && !DefaultPresetSet.Contains(AssetData.GetSoftObjectPath()))
				{
					DefaultPresets.Add(AssetData);
					DefaultPresetSet.Add(AssetData.GetSoftObjectPath());
					if (DefaultPresetDisplayName.IsEmpty())
					{
						ensure(AssetData.GetTagValue(FRegistryTags::DisplayNameTag, DefaultPresetDisplayName));
					}

					// Find the best match based on asset types supported by the translator
					int32 AssetSupportedAssetTypesAsInt;
					if (ensure(AssetData.GetTagValue<int32>(FRegistryTags::AssetTypeTag, AssetSupportedAssetTypesAsInt)))
					{
						const EInterchangeTranslatorAssetType AssetSupportedAssetType = static_cast<EInterchangeTranslatorAssetType>(AssetSupportedAssetTypesAsInt);
						if (AssetSupportedAssetType != EInterchangeTranslatorAssetType::None && (SupportedAssetTypes ^ AssetSupportedAssetType) < AssetSupportedAssetType)
						{
							ensure(AssetData.GetTagValue(FRegistryTags::DisplayNameTag, DefaultPresetDisplayName));
						}
					}
				}
			}
		}

		{
			FARFilter Filter;
			Filter.ClassPaths.Add(UInterchangeImportPresetAsset::StaticClass()->GetClassPathName());
			Filter.bRecursiveClasses = true;
			Filter.bRecursivePaths = true;

			TArray<FAssetData> AssetList;
			AssetRegistry.GetAssets(Filter, AssetList);

			EditablePresets.Reset();
			for (const FAssetData& AssetData : AssetList)
			{
				if (IsValidAsset(AssetData) && !DefaultPresetSet.Contains(AssetData.GetSoftObjectPath()))
				{
					EditablePresets.Add(AssetData);
				}
			}
		}

		return DefaultPresetDisplayName;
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
}
