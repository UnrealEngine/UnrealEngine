// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PCGMegaPlantOutput.h"
#include "PCGContext.h"
#include "Helpers/PCGHelpers.h"
#include "Misc/PackageName.h"

#define LOCTEXT_NAMESPACE "PCGMegaPlantOutput"

FString FormatLongPackageNameErrorCode(const FPackageName::EErrorCode ErrorCode)
{
	switch (ErrorCode)
	{
	case FPackageName::EErrorCode::PackageNameUnknown:
		return "Unknown Export Path error";
	case FPackageName::EErrorCode::PackageNameEmptyPath:
		return "Empty Export Path";
	case FPackageName::EErrorCode::PackageNamePathNotMounted:
		return "Mount Point for Export Path is not valid";
	case FPackageName::EErrorCode::PackageNamePathIsMemoryOnly:
		return "Export Path exists in memory only. ";
	case FPackageName::EErrorCode::PackageNameSpacesNotAllowed:
		return "Spaces are not allowed in Export Path";	
	case FPackageName::EErrorCode::PackageNameContainsInvalidCharacters:
		return FString::Printf(TEXT("Export Path contains one of \n%s\n Invalid Characters"), TEXT(R"(\\:*?\"<>|' ,.&!~\n\r\t@#)"));
	case FPackageName::EErrorCode::LongPackageNames_PathTooShort:
		return "Export Path is too small to be a valid path";
	case FPackageName::EErrorCode::LongPackageNames_PathWithNoStartingSlash:
		return "Export Path has to start with a slash [/]";
	case FPackageName::EErrorCode::LongPackageNames_PathWithTrailingSlash:
		return "Export Path cannot end with a slash [/]";
	case FPackageName::EErrorCode::LongPackageNames_PathWithDoubleSlash:
		return "Export Path contains a double slash [/]";
	}
	return FString();
}

UPCGMegaPlantOutputSettings::UPCGMegaPlantOutputSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		static FString DefaultMeshName = "MegaPlantOutput";
		static FString DefaultAssetPath = "/Game/MegaPlants/";
		ExportSettings.Initialize(DefaultAssetPath, DefaultMeshName);
	}
}

TArray<FPCGPinProperties> UPCGMegaPlantOutputSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);
	Pin.SetRequiredPin();
	Pin.SetAllowMultipleConnections(false);
	Pin.bInvisiblePin = true;

	return Properties;
}

FPCGElementPtr UPCGMegaPlantOutputSettings::CreateElement() const
{
	return MakeShared<UPCGMegaPlantOutputElement>();
}

bool UPCGMegaPlantOutputElement::ExecuteInternal(FPCGContext* InContext) const
{
	const UPCGMegaPlantOutputSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantOutputSettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(Input.Data))
		{
			const FString OutputPath = Settings->ExportSettings.ContentBrowserFolder.Path;
			if (FPackageName::EErrorCode ErrorCode; !FPackageName::IsValidLongPackageName(OutputPath, false, &ErrorCode))
			{
				PCGLog::LogErrorOnGraph(FText::FromString(FormatLongPackageNameErrorCode(ErrorCode)), InContext);
				return true;
			}

			FManagedArrayCollection OutCollection = InputData->GetCollection();

			UPCGMegaPlantData* MegaPlantData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);
			MegaPlantData->Initialize(MoveTemp(OutCollection));

			InContext->OutputData.TaggedData.Emplace(MegaPlantData);
		}
		else
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
