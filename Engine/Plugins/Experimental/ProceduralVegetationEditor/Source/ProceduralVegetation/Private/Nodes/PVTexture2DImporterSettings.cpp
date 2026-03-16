// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVTexture2DImporterSettings.h"
#include "PVImportCommon.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrowthData.h"
#include "ProceduralVegetationPreset.h"
#include "Params/PVImportTexture2DParams.h"
#include "Implementations/PVImporter_Texture2D.h"

#include "PCGContext.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "PVTexture2DImporterSettings"

namespace PVTexture2DImporterSettings
{
	const static FName CombinedOutputPinName = TEXT("CombinedOutput");

	FName GetPlantPinName(int32 PlantIndex)
	{
		return *FString::Printf(TEXT("Plant %d"), PlantIndex);
	}
}

UPVTexture2DImporterSettings::UPVTexture2DImporterSettings()
{
#if WITH_EDITORONLY_DATA
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TextureVisualizationMaterialRef(TEXT("/Script/Engine.Material'/Engine/Engine_MI_Shaders/M_Shader_SimpleTranslucent.M_Shader_SimpleTranslucent'"));
	TextureVisualizationMaterial = TextureVisualizationMaterialRef.Object;

	FPVVisualizationSettings& BranchHierarchyVisualization = Visualization.DebugSettings.VisualizationSettings.AddDefaulted_GetRef();
	BranchHierarchyVisualization.DebugType = EPVDebugType::Custom;
	BranchHierarchyVisualization.bShowAnchorPoints = false;
	BranchHierarchyVisualization.bDrawPointAsMesh = false;
	BranchHierarchyVisualization.AttributeToFilter = PVImportNames::BranchHierarchyAttribute;
	BranchHierarchyVisualization.CustomGroupToFilter = PVImportNames::BranchHierarchyGroup;
	BranchHierarchyVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Curve;

	FPVVisualizationSettings& PixelSamplingVisualization = Visualization.DebugSettings.VisualizationSettings.AddDefaulted_GetRef();
	PixelSamplingVisualization.DebugType = EPVDebugType::Custom;
	PixelSamplingVisualization.bShowAnchorPoints = false;
	PixelSamplingVisualization.bDrawPointAsMesh = false;
	PixelSamplingVisualization.bUsePivotAsPosition = true;
	PixelSamplingVisualization.AttributeToFilter = PVImportNames::PixelValueAttribute;
	PixelSamplingVisualization.CustomGroupToFilter = PVImportNames::PixelsDebugGroup;
	PixelSamplingVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
	PixelSamplingVisualization.Color = FColor(0, 0, 255);
	PixelSamplingVisualization.GizmoScale = 3.000000;
#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITOR
FText UPVTexture2DImporterSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Texture 2D Importer"); 
}

FText UPVTexture2DImporterSettings::GetNodeTooltipText() const
{	
	return FText::GetEmpty();
}
#endif

TArray<FPCGPinProperties> UPVTexture2DImporterSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

TArray<FPCGPinProperties> UPVTexture2DImporterSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;
	
	FPCGPinProperties& CombinedOutputPin = Properties.Emplace_GetRef(PVTexture2DImporterSettings::CombinedOutputPinName, GetOutputPinTypeIdentifier());
	CombinedOutputPin.bAllowMultipleData = false;

	for (int32 i = 0; i < Params.PlantSettings.Num(); i++)
	{
		FPCGPinProperties& Pin = Properties.Emplace_GetRef(PVTexture2DImporterSettings::GetPlantPinName(i), GetOutputPinTypeIdentifier());
		Pin.bAllowMultipleData = false;
	}
	return Properties;
}

FPCGDataTypeIdentifier UPVTexture2DImporterSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVTexture2DImporterSettings::CreateElement() const
{
	return MakeShared<FPVTexture2DImporterElement>();
}

bool FPVTexture2DImporterElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVTexture2DImporterElement::ExecuteInternal);

	check(InContext);

	const UPVTexture2DImporterSettings* Settings = InContext->GetInputSettings<UPVTexture2DImporterSettings>();
	check(Settings);

	if (!Settings->Params.Texture2DAsset)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("MissingTexture2DAsset", "Texture2D asset not set"), InContext);
		return true;
	}

	if (Settings->Params.PlantSettings.Num() == 0)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoPlantSettings", "No plant settings added"), InContext);
		return true;
	}

	const static TArray<FPVVisualizationSettings> VisualizationSettings = Invoke([]()
	{
		TArray<FPVVisualizationSettings> OutVisualizationSettings;

		FPVVisualizationSettings& PerimeterCurveVisualization = OutVisualizationSettings.AddDefaulted_GetRef();
		PerimeterCurveVisualization.DebugType = EPVDebugType::Custom;
		PerimeterCurveVisualization.bShowAnchorPoints = false;
		PerimeterCurveVisualization.AttributeToFilter = PVImportNames::PerimeterCurveAttribute;
		PerimeterCurveVisualization.CustomGroupToFilter = PVImportNames::PerimeterCurveGroup;
		PerimeterCurveVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Curve;

		FPVVisualizationSettings& TipVisualization = OutVisualizationSettings.AddDefaulted_GetRef();
		TipVisualization.DebugType = EPVDebugType::Custom;
		TipVisualization.bShowAnchorPoints = false;
		TipVisualization.bDrawPointAsMesh = false;
		TipVisualization.bUsePivotAsPosition = false;
		TipVisualization.AttributeToFilter = PVImportNames::TipVisualizationAttribute;
		TipVisualization.CustomGroupToFilter = PVImportNames::TipVisualizationGroup;
		TipVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
		TipVisualization.Color = FColor::Red;
		TipVisualization.GizmoScale = 6.5f;

		FPVVisualizationSettings& UserRootPositionsVisualization = OutVisualizationSettings.AddDefaulted_GetRef();
		UserRootPositionsVisualization.DebugType = EPVDebugType::Custom;
		UserRootPositionsVisualization.bShowAnchorPoints = false;
		UserRootPositionsVisualization.bDrawPointAsMesh = false;
		UserRootPositionsVisualization.AttributeToFilter = PVImportNames::UserRootPositionsAttribute;
		UserRootPositionsVisualization.CustomGroupToFilter = PVImportNames::UserRootPositionsGroup;
		UserRootPositionsVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
		UserRootPositionsVisualization.Color = FColor::Blue;
		UserRootPositionsVisualization.GizmoScale = 10;

		FPVVisualizationSettings& LabelVisualization = OutVisualizationSettings.AddDefaulted_GetRef();
		LabelVisualization.DebugType = EPVDebugType::Custom;
		LabelVisualization.bShowAnchorPoints = false;
		LabelVisualization.CustomGroupToFilter = PVImportNames::LabelsGroup;
		LabelVisualization.AttributeToFilter = PVImportNames::LabelTextAttribute;
		LabelVisualization.CustomPivotPositionAttributeName = PVImportNames::LabelPositionAttribute;
		LabelVisualization.CustomPivotScaleAttributeName = PVImportNames::LabelScaleAttribute;
		LabelVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Text;
		LabelVisualization.Color = FColor::Black;
		LabelVisualization.TextScale = 10.f;

		return OutVisualizationSettings;
	});

	const UMaterialInstanceDynamic* TextureVisualizationMaterialInstance = Invoke([&]()
	{
		UMaterialInstanceDynamic* OutMaterialInstance = nullptr;

#if WITH_EDITOR
		if (Settings->TextureVisualizationMaterial)
		{
			OutMaterialInstance = UMaterialInstanceDynamic::Create(Settings->TextureVisualizationMaterial, nullptr);
			OutMaterialInstance->SetFlags(RF_Transient);

			const FTaskTagScope Scope(ETaskTag::EParallelGameThread); // Needed for SetTextureParameterValue
			OutMaterialInstance->SetTextureParameterValue(TEXT("Diffuse"), Settings->Params.Texture2DAsset);
			OutMaterialInstance->SetTextureParameterValue(TEXT("OpacityMask"), Settings->Params.Texture2DAsset);
		}
#endif

		return OutMaterialInstance;
	});

	FPVImportTexture2DOutput ImportTexture2DOutput;
	const auto ImportResult = PV::Texture2DImport::ImportGrowthDataFromTexture2D(
		Settings->Params,
		Settings->DebugParams,
		TextureVisualizationMaterialInstance,
		ImportTexture2DOutput
	);
	if (ImportResult != PV::Texture2DImport::EImportResult::Success)
	{
		return false;
	}

	// Add Combined output
	{
		UPVGrowthData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

		OutVariantData->AddManagedResource(TextureVisualizationMaterialInstance);
#if WITH_EDITOR
		OutVariantData->AddVisualizationCollection(ImportTexture2DOutput.VisualizationCollection, VisualizationSettings);
#endif

		if (ImportTexture2DOutput.DebugCollection.IsSet() && PV::Utilities::DebugModeEnabled())
		{
			OutVariantData->Initialize(MoveTemp(ImportTexture2DOutput.DebugCollection.GetValue()));
		}
		else
		{
			OutVariantData->Initialize(MoveTemp(ImportTexture2DOutput.CombinedPlantCollection));
		}

		FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
		CollectionOutput.Data = OutVariantData;
		CollectionOutput.Pin = PVTexture2DImporterSettings::CombinedOutputPinName;
	}

	// Add per-plant pin output
	for (int32 i = 0; i < ImportTexture2DOutput.PlantCollections.Num(); ++i)
	{
		UPVGrowthData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
		OutVariantData->Initialize(MoveTemp(ImportTexture2DOutput.PlantCollections[i]));

		// TODO: For now we add the visualization to all outputs as we cannot control which pin gets inspected
		OutVariantData->AddManagedResource(TextureVisualizationMaterialInstance);
#if WITH_EDITOR
		OutVariantData->AddVisualizationCollection(ImportTexture2DOutput.VisualizationCollection, VisualizationSettings);
#endif

		FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
		CollectionOutput.Data = OutVariantData;
		CollectionOutput.Pin = PVTexture2DImporterSettings::GetPlantPinName(i);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE