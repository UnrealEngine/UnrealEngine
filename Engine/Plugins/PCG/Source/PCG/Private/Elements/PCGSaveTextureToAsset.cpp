// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGSaveTextureToAsset.h"

#include "PCGAssetExporterUtils.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "Data/PCGTextureData.h"
#include "Helpers/PCGTextureHelpers.h"
#include "Metadata/PCGMetadata.h"

#include "Engine/Texture2D.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSaveTextureToAsset)

#define LOCTEXT_NAMESPACE "PCGSaveTextureToAsset"

namespace PCGSaveTextureToAssetConstants
{
	const FName OutAssetPathLabel = TEXT("OutAssetPath");
}

TArray<FPCGPinProperties> UPCGSaveTextureToAssetSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	FPCGPinProperties& InputTexturePinProperties = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::BaseTexture, /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	InputTexturePinProperties.SetRequiredPin();

	return Properties;
}

TArray<FPCGPinProperties> UPCGSaveTextureToAssetSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGSaveTextureToAssetConstants::OutAssetPathLabel, EPCGDataType::Param);
	Pin.bAllowMultipleData = false; // Must be set after pin properties constructed
	Pin.AllowedTypes.CustomSubtype = static_cast<int32>(EPCGMetadataTypes::SoftObjectPath);

	return Properties;
}

FPCGElementPtr UPCGSaveTextureToAssetSettings::CreateElement() const
{
	return MakeShared<FPCGSaveTextureToAssetElement>();
}


void FPCGSaveTextureToAssetContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(ExportedTexture);
	Readback.AddReferencedObjects(Collector);
}

bool FPCGSaveTextureToAssetElement::ExecuteInternal(FPCGContext* InContext) const
{
	check(InContext);
	return static_cast<FPCGAssetExportContext*>(InContext)->ExecuteExport(&ExecuteExportInternal);
}

bool FPCGSaveTextureToAssetElement::ExecuteExportInternal(FPCGContext* InContext)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSaveTextureToAssetElement::Execute);
	check(InContext);

#if WITH_EDITOR
	FPCGSaveTextureToAssetContext* Context = static_cast<FPCGSaveTextureToAssetContext*>(InContext);

	const UPCGSaveTextureToAssetSettings* Settings = Context->GetInputSettings<UPCGSaveTextureToAssetSettings>();
	check(Settings);

	if (Context->Readback.GetSources().IsEmpty())
	{
		const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

		if (Inputs.IsEmpty())
		{
			return true;
		}

		if (Inputs.Num() > 1)
		{
			PCGLog::InputOutput::LogFirstInputOnlyWarning(PCGPinConstants::DefaultInputLabel, InContext);
		}

		const UPCGTexture2DSingleBaseData* InputTextureData = Cast<const UPCGTexture2DSingleBaseData>(Inputs[0].Data);

		if (!InputTextureData)
		{
			PCGLog::InputOutput::LogTypedDataNotFoundWarning(EPCGDataType::BaseTexture, PCGPinConstants::DefaultInputLabel, InContext);
			return true;
		}

		Context->Readback.Init({ InputTextureData });
	}

	// Poll readback of input texture. Sleep each tick until readback is complete.
	if (!Context->Readback.Poll(Context))
	{
		Context->PauseUntilNextFrame();
		return false;
	}

	if (!Context->ExportedTexture)
	{
		const PCGTextureHelpers::FReadbackImage& Image = Context->Readback.GetImages()[0];

		if (!Image.IsValid())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("ReadbackFailed", "Failed to read back the input texture."), InContext);
			return true;
		}

		FScopedTransaction Transaction(LOCTEXT("ExportingTexture", "Exporting texture asset from PCG"), Context->ExecutionSource.Get() && Context->ExecutionSource->GetExecutionState().UseTransactions());

		// Create the texture asset.
		UTexture2D* ExportedTexture = nullptr;

		UPCGAssetExporterUtils::CreateAsset(
			UTexture2D::StaticClass(),
			Settings->ExporterParams,
			[&ExportedTexture](const FString& PackagePath, UObject* Asset) -> bool
			{
				ExportedTexture = Cast<UTexture2D>(Asset);
				return ExportedTexture != nullptr;
			},
			Context);

		if (!ExportedTexture)
		{
			if (Settings->ExporterParams.AssetPath.IsEmpty() || Settings->ExporterParams.AssetName.IsEmpty())
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("CreateAssetFailedNoParams", "Failed to create texture asset. Invalid asset path or name was provided."), InContext);
			}
			else
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("CreateAssetFailedWithParams", "Failed to create texture asset at path '{0}' with name '{1}'."),
					FText::FromString(Settings->ExporterParams.AssetPath),
					FText::FromString(Settings->ExporterParams.AssetName)), InContext);
			}

			return true;
		}

		// Initialize exported texture with the readback data in the format matching the input texture.
		PCGTextureHelpers::InitializeTextureFromImage(*ExportedTexture, Image);

		Context->ExportedTexture = ExportedTexture;
	}

	if (!PCGTextureHelpers::IsTextureReady(*Context->ExportedTexture))
	{
		Context->PauseUntilNextFrame();
		return false;
	}

	// Create an attribute set output holding the exported texture asset path.
	UPCGParamData* OutputParamData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
	OutputParamData->Metadata->CreateAttribute<FSoftObjectPath>(TEXT("AssetPath"), FSoftObjectPath(Context->ExportedTexture), /*bAllowInterpolation=*/false, /*bOverrideParent=*/false);
	OutputParamData->Metadata->AddEntry();

	Context->OutputData.TaggedData.Emplace_GetRef().Data = OutputParamData;
#else
	PCGLog::LogErrorOnGraph(LOCTEXT("CannotExportInNonEditor", "Texture cannot be saved to an asset in non-editor builds"), InContext);
#endif // WITH_EDITOR

	return true;
}

#undef LOCTEXT_NAMESPACE
