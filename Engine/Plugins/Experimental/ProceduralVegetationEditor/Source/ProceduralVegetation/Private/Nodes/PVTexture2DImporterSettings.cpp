// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVTexture2DImporterSettings.h"

#include "IPVEditorInterface.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVGrowthData.h"
#include "ProceduralVegetationPreset.h"
#include "PVImportTexture2DParams.h"

#include "PCGContext.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "PVTexture2DImporterSettings"

UPVTexture2DImporterSettings::UPVTexture2DImporterSettings()
{
#if WITH_EDITORONLY_DATA
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TextureVisualizationMaterialRef(TEXT("/Script/Engine.Material'/Engine/Engine_MI_Shaders/M_Shader_SimpleTranslucent.M_Shader_SimpleTranslucent'"));
	TextureVisualizationMaterial = TextureVisualizationMaterialRef.Object;

	FPVVisualizationSettings& LineSegmentVisualization = DebugVisualizationSettings.VisualizationSettings.AddDefaulted_GetRef();
	LineSegmentVisualization.DebugType = EPVDebugType::Custom;
	LineSegmentVisualization.AttributeToFilter = TEXT("LineSegment");
	LineSegmentVisualization.CustomGroupToFilter = TEXT("LineSegments");
	LineSegmentVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Curve;

	FPVVisualizationSettings& PerimeterCurveVisualization = DebugVisualizationSettings.VisualizationSettings.AddDefaulted_GetRef();
	PerimeterCurveVisualization.DebugType = EPVDebugType::Custom;
	PerimeterCurveVisualization.bShowAnchorPoints = false;
	PerimeterCurveVisualization.AttributeToFilter = TEXT("PerimeterCurve");
	PerimeterCurveVisualization.CustomGroupToFilter = TEXT("PerimeterCurves");
	PerimeterCurveVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Curve;

	FPVVisualizationSettings& EndPointVisualization = DebugVisualizationSettings.VisualizationSettings.AddDefaulted_GetRef();
	EndPointVisualization.DebugType = EPVDebugType::Custom;
	EndPointVisualization.bShowAnchorPoints = false;
	EndPointVisualization.bDrawPointAsMesh = false;
	EndPointVisualization.bUsePivotAsPosition = true;
	EndPointVisualization.AttributeToFilter = TEXT("EndPoint");
	EndPointVisualization.CustomGroupToFilter = TEXT("VertexAttributes");
	EndPointVisualization.CustomPivotPositionAttributeName = "Vertex";
	EndPointVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
	EndPointVisualization.Color = FColor(39, 0, 255);
	EndPointVisualization.GizmoScale = 8.000000;

	FPVVisualizationSettings& BranchCurvesVisualization = DebugVisualizationSettings.VisualizationSettings.AddDefaulted_GetRef();
	BranchCurvesVisualization.DebugType = EPVDebugType::Custom;
	BranchCurvesVisualization.bShowAnchorPoints = false;
	BranchCurvesVisualization.bDrawPointAsMesh = false;
	BranchCurvesVisualization.AttributeToFilter = TEXT("Curve");
	BranchCurvesVisualization.CustomGroupToFilter = TEXT("BranchCurves");
	BranchCurvesVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Curve;

	FPVVisualizationSettings& RootPointsVisualization = DebugVisualizationSettings.VisualizationSettings.AddDefaulted_GetRef();
	RootPointsVisualization.DebugType = EPVDebugType::Custom;
	RootPointsVisualization.bShowAnchorPoints = false;
	RootPointsVisualization.bDrawPointAsMesh = false;
	RootPointsVisualization.AttributeToFilter = TEXT("Point");
	RootPointsVisualization.CustomGroupToFilter = TEXT("InputRootPoints");
	RootPointsVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
	RootPointsVisualization.GizmoScale = 10.000000;

	FPVVisualizationSettings& PixelSamplingVisualization = DebugVisualizationSettings.VisualizationSettings.AddDefaulted_GetRef();
	PixelSamplingVisualization.DebugType = EPVDebugType::Custom;
	PixelSamplingVisualization.bShowAnchorPoints = false;
	PixelSamplingVisualization.bDrawPointAsMesh = false;
	PixelSamplingVisualization.bUsePivotAsPosition = true;
	PixelSamplingVisualization.AttributeToFilter = TEXT("Value");
	PixelSamplingVisualization.CustomGroupToFilter = TEXT("PixelDebug");
	PixelSamplingVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
	PixelSamplingVisualization.Color = FColor(0, 0, 255);
	PixelSamplingVisualization.GizmoScale = 3.000000;
#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITOR
FText UPVTexture2DImporterSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Procedural Vegetation Texture 2D Importer"); 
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

#if WITH_EDITOR
	if (!PV::GPVEditorInterface)
	{
		return true;
	}

	UMaterialInstanceDynamic* TextureVisualizationMaterialInstance = nullptr;

	if (Settings->TextureVisualizationMaterial)
	{
		TextureVisualizationMaterialInstance = UMaterialInstanceDynamic::Create(Settings->TextureVisualizationMaterial, nullptr);
		TextureVisualizationMaterialInstance->SetFlags(RF_Transient);
		
		const FTaskTagScope Scope(ETaskTag::EParallelGameThread); // Needed for SetTextureParameterValue
		TextureVisualizationMaterialInstance->SetTextureParameterValue(TEXT("Diffuse"), Settings->Params.Texture2DAsset);
		TextureVisualizationMaterialInstance->SetTextureParameterValue(TEXT("OpacityMask"), Settings->Params.Texture2DAsset);
	}

	FPVImportTexture2DOutput ImportTexture2DOutput;
	if (!PV::GPVEditorInterface->ImportGrowthDataFromTexture2D(Settings->Params, TextureVisualizationMaterialInstance, ImportTexture2DOutput))
	{
		return false;
	}

	UPVGrowthData* OutVariantData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
	OutVariantData->Initialize(MoveTemp(ImportTexture2DOutput.OutputCollection));
	
	{
		TArray<FPVVisualizationSettings> VisualizationSettings;

		FPVVisualizationSettings& PerimeterCurveVisualization = VisualizationSettings.AddDefaulted_GetRef();
		PerimeterCurveVisualization.DebugType = EPVDebugType::Custom;
		PerimeterCurveVisualization.bShowAnchorPoints = false;
		PerimeterCurveVisualization.AttributeToFilter = TEXT("PerimeterCurve");
		PerimeterCurveVisualization.CustomGroupToFilter = TEXT("PerimeterCurves");
		PerimeterCurveVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Curve;

		FPVVisualizationSettings& EndPointVisualization = VisualizationSettings.AddDefaulted_GetRef();
		EndPointVisualization.DebugType = EPVDebugType::Custom;
		EndPointVisualization.bShowAnchorPoints = false;
		EndPointVisualization.bDrawPointAsMesh = false;
		EndPointVisualization.bUsePivotAsPosition = false;
		EndPointVisualization.AttributeToFilter = TEXT("Vertex");
		EndPointVisualization.CustomGroupToFilter = TEXT("EndPoints");
		EndPointVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
		EndPointVisualization.Color = FColor::Red;
		EndPointVisualization.GizmoScale = 6.5f;

		FPVVisualizationSettings& RootPointsVisualization = VisualizationSettings.AddDefaulted_GetRef();
		RootPointsVisualization.DebugType = EPVDebugType::Custom;
		RootPointsVisualization.bShowAnchorPoints = false;
		RootPointsVisualization.bDrawPointAsMesh = false;
		RootPointsVisualization.AttributeToFilter = TEXT("Point");
		RootPointsVisualization.CustomGroupToFilter = TEXT("InputRootPoints");
		RootPointsVisualization.VisualizationMode = EPVDebugValueVisualizationMode::Point;
		RootPointsVisualization.Color = FColor::Blue;
		RootPointsVisualization.GizmoScale = 10;

		OutVariantData->AddVisualizationCollection(MoveTemp(ImportTexture2DOutput.VisualizationCollection), MoveTemp(VisualizationSettings));
	}

	if (TextureVisualizationMaterialInstance)
	{
		OutVariantData->AddManagedResource(TextureVisualizationMaterialInstance);
	}

	FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
	CollectionOutput.Data = OutVariantData;
	CollectionOutput.Pin = TEXT("Output");
#endif

	return true;
}

#undef LOCTEXT_NAMESPACE