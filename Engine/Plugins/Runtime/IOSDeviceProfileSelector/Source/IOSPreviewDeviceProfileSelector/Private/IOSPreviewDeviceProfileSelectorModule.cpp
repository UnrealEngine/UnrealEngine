// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "PreviewDeviceScreenGeometry.h"
#include "Interfaces/IPluginManager.h"
#if WITH_IOS_DEVICE_DETECTION
#include "IOSDeviceHelper.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogIOSDPSelector, Log, All)
#define IOS_DEFAULT_DEVICE_PROFILE_NAME TEXT("IOS")

IMPLEMENT_MODULE(FIOSPreviewDeviceProfileSelectorModule, IOSPreviewDeviceProfileSelector);

struct FIOSPreviewDeviceSpec
{
	float ResX = 0.f;
	float ResY = 0.f;
	// UIKit points-to-native-pixels factor for this panel.
	float Scale = 0.f;
	// Optional geometry, landscape-native pixels (ResX x ResY space) with the notch/island on the LEFT edge.
	FVector4f SafeInsets = FVector4f::Zero();
	float CornerRadius = 0.f;
	FVector4f Cutout = FVector4f::Zero();
	bool bHasGeometry = false;
};

static TMap<TArray<FString>, FIOSPreviewDeviceSpec> DeviceModelToDeviceSpec;

// Matches a full model id like "iPhone16,1" against the ini's "Major:minor1,minor2|Major2:..." device lists.
static const FIOSPreviewDeviceSpec* FindDeviceSpecForModel(const FString& DeviceModel)
{
	for (const TPair<TArray<FString>, FIOSPreviewDeviceSpec>& Pair : DeviceModelToDeviceSpec)
	{
		for (const FString& DeviceModelName : Pair.Key)
		{
			FString MajorModelName;
			FString MinorModelNumberArray;
			DeviceModelName.Split(":", &MajorModelName, &MinorModelNumberArray);

			TArray<FString> MinorModelNumbers;
			MinorModelNumberArray.ParseIntoArray(MinorModelNumbers, TEXT(","), true);
			for (const FString& MinorModelNumber : MinorModelNumbers)
			{
				if (DeviceModel == MajorModelName + TEXT(",") + MinorModelNumber)
				{
					return &Pair.Value;
				}
			}
		}
	}
	return nullptr;
}

void FIOSPreviewDeviceProfileSelectorModule::StartupModule()
{
	FString IniPath = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("IOSDeviceProfileSelector"))->GetBaseDir(), TEXT("Config/DeviceModelsInfo.ini"));
	TArray<FString> RawInputs;
	FConfigFile DeviceModelsInfo;
	DeviceModelsInfo.Read(IniPath);
	if (DeviceModelsInfo.GetArray(TEXT("DeviceModelToDeviceSpec"), TEXT("Entry"), RawInputs))
	{
		for (const FString& Line : RawInputs)
		{
			FString RawDeviceModels, RawResXValues, RawResYValues;
			if (FParse::Value(*Line, TEXT("Devices="), RawDeviceModels) &&
				FParse::Value(*Line, TEXT("ResX="), RawResXValues) &&
				FParse::Value(*Line, TEXT("ResY="), RawResYValues))
			{
				RawDeviceModels = RawDeviceModels.TrimQuotes().TrimStartAndEnd();
				RawResXValues = RawResXValues.TrimQuotes().TrimStartAndEnd();
				RawResYValues = RawResYValues.TrimQuotes().TrimStartAndEnd();

				TArray<FString> DeviceModels;
				RawDeviceModels.ParseIntoArray(DeviceModels, TEXT("|"), true);

				FIOSPreviewDeviceSpec DeviceSpec;
				DeviceSpec.ResX = FCString::Atof(*RawResXValues);
				DeviceSpec.ResY = FCString::Atof(*RawResYValues);

				FString RawScale;
				if (FParse::Value(*Line, TEXT("Scale="), RawScale))
				{
					DeviceSpec.Scale = FCString::Atof(*RawScale.TrimQuotes());
				}

				auto ParseVector4 = [](const FString& Raw, FVector4f& Out) -> bool
				{
					TArray<FString> Parts;
					Raw.TrimQuotes().TrimStartAndEnd().ParseIntoArray(Parts, TEXT(","), true);
					if (Parts.Num() != 4)
					{
						return false;
					}
					Out = FVector4f(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2]), FCString::Atof(*Parts[3]));
					return true;
				};
				FString RawSafeInsets, RawCornerRadius, RawCutout;
				if (FParse::Value(*Line, TEXT("SafeInsets="), RawSafeInsets) && ParseVector4(RawSafeInsets, DeviceSpec.SafeInsets))
				{
					DeviceSpec.bHasGeometry = true;
				}
				if (FParse::Value(*Line, TEXT("CornerRadius="), RawCornerRadius))
				{
					DeviceSpec.CornerRadius = FCString::Atof(*RawCornerRadius.TrimQuotes());
					DeviceSpec.bHasGeometry = true;
				}
				if (FParse::Value(*Line, TEXT("Cutout="), RawCutout) && ParseVector4(RawCutout, DeviceSpec.Cutout))
				{
					DeviceSpec.bHasGeometry = true;
				}

				DeviceModelToDeviceSpec.Add(DeviceModels, DeviceSpec);
			}
		}
	}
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

const FString GetDeviceProfileNameFromDeviceModel(const FString& DeviceModel)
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

static bool GetDeviceSpecsFromJson(const FString& JsonLocation, FPIEPreviewDeviceSpecifications& OutDeviceSpecs)
{
	static TMap<const FString, FPIEPreviewDeviceSpecifications> FileLocationToDeviceSpec;
	if (FPIEPreviewDeviceSpecifications* CachedDeviceSpecs = FileLocationToDeviceSpec.Find(JsonLocation))
	{
		OutDeviceSpecs = *CachedDeviceSpecs;
		return true;
	}

	TSharedPtr<FJsonObject> JsonRootObject;
	FString Json;

	if (FFileHelper::LoadFileToString(Json, *JsonLocation))
	{
		TSharedRef<TJsonReader<> > JsonReader = TJsonReaderFactory<>::Create(Json);
		FJsonSerializer::Deserialize(JsonReader, JsonRootObject);
	}

	if (JsonRootObject.IsValid() && FJsonObjectConverter::JsonAttributesToUStruct(JsonRootObject->Values, FPIEPreviewDeviceSpecifications::StaticStruct(), &OutDeviceSpecs, 0, 0))
	{
		if (OutDeviceSpecs.IOSProperties.Version == IOS_DEVICE_PROPERTIES_VERSION)
		{
			FileLocationToDeviceSpec.Add(JsonLocation, OutDeviceSpecs);
		}
		return true;
	}

	return false;
}

bool FIOSPreviewDeviceProfileSelectorModule::IsJsonCompatible(const FString& JsonLocation)
{
	FPIEPreviewDeviceSpecifications DeviceSpecs;
	if (GetDeviceSpecsFromJson(JsonLocation, DeviceSpecs))
	{
		if (DeviceSpecs.IOSProperties.Version > IOS_DEVICE_PROPERTIES_VERSION)
		{
			UE_LOGF(LogIOSDPSelector, Log, "Json %ls was saved with a newer version than this Engine Version supports(Found v%d, Expected v%d), please update your Json by connecting the same device that generated this Json and call Generate Preview Json.",
			*JsonLocation, DeviceSpecs.IOSProperties.Version, IOS_DEVICE_PROPERTIES_VERSION);
			return false;
		}
		else if (DeviceSpecs.DevicePlatform != EPIEPreviewDeviceType::IOS)
		{
			UE_LOGF(LogIOSDPSelector, Log, "Json %ls was saved with a different DevicePlatform than IOS. ", *JsonLocation);
			return false;
		}
	}
	else
	{
		return false;
	}

	return true;
}

#if WITH_IOS_DEVICE_DETECTION
// Bakes the ini-derived geometry into an exported spec. Insets are raw OS values in landscape fractions;
// profile SafeZone.Landscape.* overrides are applied live at preview time, not baked.
static void FillDeviceSpecGeometry(const FIOSPreviewDeviceSpec& DeviceSpec, FPIEPreviewDeviceSpecifications& OutDeviceSpecs)
{
	OutDeviceSpecs.ResolutionX = (int32)DeviceSpec.ResX;
	OutDeviceSpecs.ResolutionY = (int32)DeviceSpec.ResY;
	OutDeviceSpecs.InsetsLeft = DeviceSpec.SafeInsets.X / DeviceSpec.ResX;
	OutDeviceSpecs.InsetsTop = DeviceSpec.SafeInsets.Y / DeviceSpec.ResY;
	OutDeviceSpecs.InsetsRight = DeviceSpec.SafeInsets.Z / DeviceSpec.ResX;
	OutDeviceSpecs.InsetsBottom = DeviceSpec.SafeInsets.W / DeviceSpec.ResY;

	if (DeviceSpec.CornerRadius > 0.f)
	{
		// Positions 0..3 = TL, TR, BR, BL with arc centers inset by the radius.
		const float Radius = DeviceSpec.CornerRadius;
		const FVector2f Centers[4] = { FVector2f(Radius, Radius), FVector2f(DeviceSpec.ResX - Radius, Radius), FVector2f(DeviceSpec.ResX - Radius, DeviceSpec.ResY - Radius), FVector2f(Radius, DeviceSpec.ResY - Radius) };
		for (int32 Position = 0; Position < 4; ++Position)
		{
			FPIEPreviewDeviceRoundedCorner& Corner = OutDeviceSpecs.RoundedCorners.AddDefaulted_GetRef();
			Corner.Position = Position;
			Corner.Radius = Radius;
			Corner.CenterX = Centers[Position].X;
			Corner.CenterY = Centers[Position].Y;
		}
	}
	if (DeviceSpec.Cutout != FVector4f::Zero())
	{
		FPIEPreviewDeviceCutout& Cutout = OutDeviceSpecs.Cutouts.AddDefaulted_GetRef();
		Cutout.Left = DeviceSpec.Cutout.X;
		Cutout.Top = DeviceSpec.Cutout.Y;
		Cutout.Right = DeviceSpec.Cutout.Z;
		Cutout.Bottom = DeviceSpec.Cutout.W;
	}
}

void ExportDeviceProfile(const FString& OutPath, const FString& DeviceName)
{
	// instantiate an FPIEPreviewDeviceSpecifications instance and its values
	FPIEPreviewDeviceSpecifications DeviceSpecs;
	DeviceSpecs.DevicePlatform = EPIEPreviewDeviceType::IOS;
	DeviceSpecs.IOSProperties.Version = IOS_DEVICE_PROPERTIES_VERSION;
	DeviceSpecs.IOSProperties.DeviceModel = DeviceName;
	if (const FIOSPreviewDeviceSpec* FoundSpec = FindDeviceSpecForModel(DeviceName))
	{
		if (FoundSpec->bHasGeometry && FoundSpec->ResX > 0.f && FoundSpec->ResY > 0.f)
		{
			FillDeviceSpecGeometry(*FoundSpec, DeviceSpecs);
		}
	}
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

static void MakeOutdatedDeviceSpecCompatible(FPIEPreviewDeviceSpecifications& OutDeviceSpecs)
{

}

void FIOSPreviewDeviceProfileSelectorModule::GetDeviceParametersFromJson(FString& JsonLocation, TMap<FString, FString>& OutDeviceParameters)
{
	FPIEPreviewDeviceSpecifications DeviceSpecs;
	if (GetDeviceSpecsFromJson(JsonLocation, DeviceSpecs))
	{
		if(DeviceSpecs.IOSProperties.Version < IOS_DEVICE_PROPERTIES_VERSION)
		{
			MakeOutdatedDeviceSpecCompatible(DeviceSpecs);
			UE_LOGF(LogIOSDPSelector, Log, "Json %ls is using an Outdated Json Version(Found v%d, Expected v%d), please update your Json by connecting the same device that generated this Json and call Generate Preview Json.", 
			*JsonLocation, DeviceSpecs.IOSProperties.Version, IOS_DEVICE_PROPERTIES_VERSION);
		}

		FPIEIOSDeviceProperties& IOSProperties = DeviceSpecs.IOSProperties;
		OutDeviceParameters.Add((TEXT("SRC_DeviceModel")), IOSProperties.DeviceModel);
	}
	else
	{
		UE_LOGF(LogIOSDPSelector, Log, "Json %ls failed to load", *JsonLocation);
		return;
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
	// Portrait only when the project exclusively supports portrait, mirroring the Android selector.
	bool bSupportsPortrait = false;
	bool bSupportsUpsideDown = false;
	bool bSupportsLandscapeLeft = false;
	bool bSupportsLandscapeRight = false;
	const TCHAR* IOSSettingsSection = TEXT("/Script/IOSRuntimeSettings.IOSRuntimeSettings");
	GConfig->GetBool(IOSSettingsSection, TEXT("bSupportsPortraitOrientation"), bSupportsPortrait, GEngineIni);
	GConfig->GetBool(IOSSettingsSection, TEXT("bSupportsUpsideDownOrientation"), bSupportsUpsideDown, GEngineIni);
	GConfig->GetBool(IOSSettingsSection, TEXT("bSupportsLandscapeLeftOrientation"), bSupportsLandscapeLeft, GEngineIni);
	GConfig->GetBool(IOSSettingsSection, TEXT("bSupportsLandscapeRightOrientation"), bSupportsLandscapeRight, GEngineIni);
	const bool bNeedPortrait = (bSupportsPortrait || bSupportsUpsideDown) && !(bSupportsLandscapeLeft || bSupportsLandscapeRight);

	const FString IPhone = TEXT("iPhone");
	const FString IPad = TEXT("iPad");
	if (const FString* DeviceModel = InSelectorProperties.Find(TEXT("SRC_DeviceModel")))
	{
		// Fallbacks if we do not find the model.
		if (DeviceModel->StartsWith(IPhone))
		{
			ConstrainedAspectRatio = bNeedPortrait ? 9.f/19.5f : 19.5f/9.f;
		}
		else if (DeviceModel->StartsWith(IPad))
		{
			ConstrainedAspectRatio = bNeedPortrait ? 3.f/4.f : 4.f/3.f;
		}

		if (const FIOSPreviewDeviceSpec* FoundSpec = FindDeviceSpecForModel(*DeviceModel))
		{
			if (FoundSpec->ResX != 0.f && FoundSpec->ResY != 0.f)
			{
				ConstrainedAspectRatio = bNeedPortrait ? (FoundSpec->ResY / FoundSpec->ResX) : (FoundSpec->ResX / FoundSpec->ResY);
			}
		}
	}
	SelectorProperties = InSelectorProperties;
}

TMap<FString, FString> FIOSPreviewDeviceProfileSelectorModule::GetSelectorProperties() const
{
	return SelectorProperties;
}

void FIOSPreviewDeviceProfileSelectorModule::ApplyPreviewDeviceSafeZoneOverrides(FPreviewDeviceScreenGeometry& InOutGeometry, const FString& DeviceProfileName, bool bLandscape)
{
	// The device runtime binds SafeZone.Landscape.* only in landscape orientations; portrait uses raw OS insets.
	if (!bLandscape || !InOutGeometry.IsSet() || DeviceProfileName.IsEmpty())
	{
		return;
	}
	// The points-to-pixels factor comes from the previewed model's ini spec, not the Json.
	const FString* DeviceModel = SelectorProperties.Find(TEXT("SRC_DeviceModel"));
	const FIOSPreviewDeviceSpec* FoundSpec = DeviceModel != nullptr ? FindDeviceSpecForModel(*DeviceModel) : nullptr;
	if (FoundSpec == nullptr || FoundSpec->Scale <= 0.0f)
	{
		return;
	}
	UDeviceProfile* Profile = UDeviceProfileManager::Get().FindProfile(DeviceProfileName, false);
	if (Profile == nullptr)
	{
		return;
	}
	// Geometry keeps the notch on the LEFT edge, so screen-left takes the "Right" cvar (see IOSApplication::RebuildDisplayMetrics).
	const TCHAR* CVarNames[4] = { TEXT("SafeZone.Landscape.Right"), TEXT("SafeZone.Landscape.Top"), TEXT("SafeZone.Landscape.Left"), TEXT("SafeZone.Landscape.Bottom") };
	float* Fractions[4] = { &InOutGeometry.InsetsLeft, &InOutGeometry.InsetsTop, &InOutGeometry.InsetsRight, &InOutGeometry.InsetsBottom };
	const float AxisLengths[4] = { float(InOutGeometry.ResolutionX), float(InOutGeometry.ResolutionY), float(InOutGeometry.ResolutionX), float(InOutGeometry.ResolutionY) };
	for (int32 Side = 0; Side < 4; ++Side)
	{
		float PointValue = -1.0f;
		if (Profile->GetConsolidatedCVarValue(CVarNames[Side], PointValue) && PointValue >= 0.0f)
		{
			*Fractions[Side] = PointValue * FoundSpec->Scale / AxisLengths[Side];
		}
	}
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