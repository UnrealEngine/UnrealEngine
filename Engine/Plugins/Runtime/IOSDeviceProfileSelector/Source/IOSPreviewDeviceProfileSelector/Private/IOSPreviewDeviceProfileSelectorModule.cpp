// Copyright Epic Games, Inc. All Rights Reserved.

#include "IOSPreviewDeviceProfileSelectorModule.h"
#include "HAL/PlatformMisc.h"
#include "Modules/ModuleManager.h"
#include "PIEPreviewDeviceSpecification.h"
#include "JsonObjectConverter.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Internationalization/Regex.h"
#include "Misc/ConfigCacheIni.h"
#include "DataDrivenShaderPlatformInfo.h"
#if WITH_IOS_DEVICE_DETECTION
#include "IOSDeviceHelper.h"
#endif

#define IOS_DEFAULT_DEVICE_PROFILE_NAME TEXT("IOS")

IMPLEMENT_MODULE(FIOSPreviewDeviceProfileSelectorModule, IOSPreviewDeviceProfileSelector);


void FIOSPreviewDeviceProfileSelectorModule::StartupModule()
{
}


void FIOSPreviewDeviceProfileSelectorModule::ShutdownModule()
{
}


FString const FIOSPreviewDeviceProfileSelectorModule::GetRuntimeDeviceProfileName()
{
	// We are not expecting this module to have GetRuntimeDeviceProfileName called directly.
	// IOS ProfileSelectorModule runtime is in FIOSDeviceProfileSelectorModule.
	// Use GetDeviceProfileName.
	checkNoEntry();
	return FString();
}

const FString GetDeviceProfileNameFromDeviceModel(FString& DeviceModel)
{
	TArray<FString> MappingSections;
	MappingSections.Add(TEXT("IOSDeviceMappings"));
	MappingSections.Add(TEXT("IOSFallbackDeviceMappings"));
	for (FString& DeviceMappingSection : MappingSections)
	{
		TArray<FString> Mappings;
		FConfigCacheIni* PlatformEngineIni = FConfigCacheIni::ForPlatform("IOS");
		if (PlatformEngineIni && PlatformEngineIni->GetSection(*DeviceMappingSection, Mappings, GDeviceProfilesIni))
		{
			for (const FString& MappingString : Mappings)
			{
				FString MappingRegex, ProfileName;
				if (MappingString.Split(TEXT("="), &MappingRegex, &ProfileName))
				{
					const FRegexPattern RegexPattern(MappingRegex);
					FRegexMatcher RegexMatcher(RegexPattern, *DeviceModel);
					if (RegexMatcher.FindNext())
					{
						return ProfileName;
					}
				}
				else
				{
					FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Invalid %s: %s") LINE_TERMINATOR, *DeviceMappingSection, *MappingString);
				}
			}
		}
	}

	return IOS_DEFAULT_DEVICE_PROFILE_NAME;
}

const FString FIOSPreviewDeviceProfileSelectorModule::GetDeviceProfileName()
{
	// ensure SelectorProperties does actually contain our parameters
	FString IOSDeviceProfileName = IOS_DEFAULT_DEVICE_PROFILE_NAME;
	check(SelectorProperties.Num() > 0);
	
	FString DeviceModel;
	if (GetSelectorPropertyValue(TEXT("SRC_DeviceModel"), DeviceModel))
	{
		IOSDeviceProfileName = GetDeviceProfileNameFromDeviceModel(DeviceModel);
	}
	return IOSDeviceProfileName;
}

#if WITH_EDITOR

bool FIOSPreviewDeviceProfileSelectorModule::CanExportDeviceParametersToJson()
{ 
#if WITH_IOS_DEVICE_DETECTION
	return true; 
#else
	return false;
#endif
};

#if WITH_IOS_DEVICE_DETECTION
void ExportDeviceProfile(const FString& OutPath, const FString& DeviceName)
{
	// instantiate an FPIEPreviewDeviceSpecifications instance and its values
	FPIEPreviewDeviceSpecifications DeviceSpecs;
	DeviceSpecs.DevicePlatform = EPIEPreviewDeviceType::IOS;
	DeviceSpecs.IOSProperties.DeviceModel = DeviceName;
	// create a JSon object from the above structure
	TSharedPtr<FJsonObject> JsonObject = FJsonObjectConverter::UStructToJsonObject<FPIEPreviewDeviceSpecifications>(DeviceSpecs);

	// remove Android and switch fields
	JsonObject->RemoveField(TEXT("AndroidProperties"));
	JsonObject->RemoveField(TEXT("switchProperties"));

	// serialize the JSon object to string
	FString OutputString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
	FJsonSerializer::Serialize(JsonObject.ToSharedRef(), Writer);

	// export file to disk
	FFileHelper::SaveStringToFile(OutputString, *OutPath);
}
#endif

void FIOSPreviewDeviceProfileSelectorModule::ExportDeviceParametersToJson(FString& FolderLocation, TArray<FString>& OutExportedFiles)
{
#if WITH_IOS_DEVICE_DETECTION
	TSet<FString> AlreadyExported;
	TArray<FLibIMobileDevice> ParsedDevices = FIOSDeviceHelper::GetLibIMobileDevices();
	for (FLibIMobileDevice& Device : ParsedDevices)
	{
		FString DeviceModel = Device.DeviceType;
		if (!AlreadyExported.Find(DeviceModel))
		{
			FString ExportPath = FolderLocation / (GetDeviceProfileNameFromDeviceModel(DeviceModel) + TEXT(".json"));
			OutExportedFiles.Add(ExportPath);
			ExportDeviceProfile(ExportPath, DeviceModel);
			AlreadyExported.Add(DeviceModel);
		}
	}
#endif
}

void FIOSPreviewDeviceProfileSelectorModule::GetDeviceParametersFromJson(FString& JsonLocation, TMap<FString, FString>& OutDeviceParameters)
{
	TSharedPtr<FJsonObject> JsonRootObject;
	FString Json;

	if (FFileHelper::LoadFileToString(Json, *JsonLocation))
	{
		TSharedRef<TJsonReader<> > JsonReader = TJsonReaderFactory<>::Create(Json);
		FJsonSerializer::Deserialize(JsonReader, JsonRootObject);
	}

	FPIEPreviewDeviceSpecifications DeviceSpecs;
	if (JsonRootObject.IsValid() && FJsonObjectConverter::JsonAttributesToUStruct(JsonRootObject->Values, FPIEPreviewDeviceSpecifications::StaticStruct(), &DeviceSpecs, 0, 0))
	{
		FPIEIOSDeviceProperties& IOSProperties = DeviceSpecs.IOSProperties;
		OutDeviceParameters.Add((TEXT("SRC_DeviceModel")), IOSProperties.DeviceModel);
	}
}

const EShaderPlatform FIOSPreviewDeviceProfileSelectorModule::GetPreviewShaderPlatform()
{
	EShaderPlatform ParentShaderPlatform = SP_METAL_ES3_1_IOS;

	EShaderPlatform PreviewPlatform = SP_NumPlatforms;
	for (int32 PlatformIndex = SP_CUSTOM_PLATFORM_FIRST; PlatformIndex < SP_NumPlatforms; PlatformIndex++)
	{
		EShaderPlatform PreviewPlatformToCheck = EShaderPlatform(PlatformIndex);
		if (FDataDrivenShaderPlatformInfo::IsValid(PreviewPlatformToCheck) &&
			FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(PreviewPlatformToCheck) &&
			FDataDrivenShaderPlatformInfo::GetPreviewShaderPlatformParent(PreviewPlatformToCheck) == ParentShaderPlatform)
		{
			PreviewPlatform = PreviewPlatformToCheck;
			break;
		}
	}
	return PreviewPlatform;
}

void FIOSPreviewDeviceProfileSelectorModule::SetSelectorProperties(const TMap<FString, FString>& InSelectorProperties)
{
	SelectorProperties = InSelectorProperties;
}

bool FIOSPreviewDeviceProfileSelectorModule::GetSelectorPropertyValue(const FName& PropertyType, FString& PropertyValueOUT)
{
	if (const FString* Found = SelectorProperties.Find(PropertyType.ToString()))
	{
		PropertyValueOUT = *Found;
		return true;
	}

	return false;
}

#endif