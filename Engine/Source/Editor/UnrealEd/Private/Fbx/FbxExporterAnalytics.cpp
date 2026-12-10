// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FbxExporterAnalytics.h"

#include "AnalyticsEventAttribute.h"
#include "EngineAnalytics.h"
#include "Exporters/FbxExportOption.h"
#include "FbxExporter.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/IAnalyticsProvider.h"
#include "Misc/EngineVersion.h"
#include "UObject/Class.h"

void UnFbx::FbxExporterAnalytics::AddExportOptionsAttributes(const UFbxExportOption& Options, TArray<FAnalyticsEventAttribute>& InOutAttributes)
{
	const static UEnum* FbxExportCompatibilityEnum = StaticEnum<EFbxExportCompatibility>();
	const static UEnum* MovieSceneBakeTypeEnum = StaticEnum<EMovieSceneBakeType>();
	const static UEnum* FbxMaterialBakeModeEnum = StaticEnum<EFbxMaterialBakeMode>();

	InOutAttributes.Emplace(TEXT("ExportOpt FbxExportCompatibility"), FbxExportCompatibilityEnum->GetNameStringByValue((int64)Options.FbxExportCompatibility));
	InOutAttributes.Emplace(TEXT("ExportOpt ASCII"), Options.bASCII);
	InOutAttributes.Emplace(TEXT("ExportOpt ForceFrontXAxis"), Options.bForceFrontXAxis);
	InOutAttributes.Emplace(TEXT("ExportOpt VertexColor"), Options.VertexColor);
	InOutAttributes.Emplace(TEXT("ExportOpt LevelOfDetail"), Options.LevelOfDetail);
	InOutAttributes.Emplace(TEXT("ExportOpt Collision"), Options.Collision);
	InOutAttributes.Emplace(TEXT("ExportOpt ExportSourceMesh"), Options.bExportSourceMesh);
	InOutAttributes.Emplace(TEXT("ExportOpt ExportMorphTargets"), Options.bExportMorphTargets);
	InOutAttributes.Emplace(TEXT("ExportOpt ExportClothGeometry"), Options.bExportClothGeometry);
	InOutAttributes.Emplace(TEXT("ExportOpt ExportPreviewMesh"), Options.bExportPreviewMesh);
	InOutAttributes.Emplace(TEXT("ExportOpt MapSkeletalMotionToRoot"), Options.MapSkeletalMotionToRoot);
	InOutAttributes.Emplace(TEXT("ExportOpt ExportLocalTime"), Options.bExportLocalTime);
	InOutAttributes.Emplace(TEXT("ExportOpt BakeCameraAndLightAnimation"), MovieSceneBakeTypeEnum->GetNameStringByValue((int64)Options.BakeCameraAndLightAnimation));
	InOutAttributes.Emplace(TEXT("ExportOpt BakeActorAnimation"), MovieSceneBakeTypeEnum->GetNameStringByValue((int64)Options.BakeActorAnimation));
	InOutAttributes.Emplace(TEXT("ExportOpt BakeMaterialInputs"), FbxMaterialBakeModeEnum->GetNameStringByValue((int64)Options.BakeMaterialInputs));
	InOutAttributes.Emplace(TEXT("ExportOpt DefaultMaterialBakeSize"), Options.DefaultMaterialBakeSize.Size.ToString());
	InOutAttributes.Emplace(TEXT("ExportOpt DefaultMaterialBakeSizeAutoDetect"), Options.DefaultMaterialBakeSize.bAutoDetect);
}

void UnFbx::FbxExporterAnalytics::AddExportCountAttributes(const FFbxExportAnalyticsCounters& Counters, TArray<FAnalyticsEventAttribute>& InOutAttributes)
{
	InOutAttributes.Emplace(TEXT("NumActors"), Counters.NumActors);
	InOutAttributes.Emplace(TEXT("NumStaticMeshes"), Counters.NumStaticMeshes);
	InOutAttributes.Emplace(TEXT("NumSkeletalMeshes"), Counters.NumSkeletalMeshes);
	InOutAttributes.Emplace(TEXT("NumAnimSequences"), Counters.NumAnimSequences);
	InOutAttributes.Emplace(TEXT("NumLights"), Counters.NumLights);
	InOutAttributes.Emplace(TEXT("NumCameras"), Counters.NumCameras);
	InOutAttributes.Emplace(TEXT("NumLandscapes"), Counters.NumLandscapes);
	InOutAttributes.Emplace(TEXT("NumBrushes"), Counters.NumBrushes);
}

void UnFbx::FbxExporterAnalytics::SendAnalytics(TArray<FAnalyticsEventAttribute>&& InAttributes, const FString& AssetType, bool bAutomated, double ElapsedSeconds, const FString& Extension)
{
	if (!FEngineAnalytics::IsAvailable())
	{
		return;
	}

	TArray<FAnalyticsEventAttribute> Attributes(MoveTemp(InAttributes));
	Attributes.Emplace(TEXT("Automated"), bAutomated);
	Attributes.Emplace(TEXT("FileExtension"), Extension);
	Attributes.Emplace(TEXT("TimeTaken.Seconds"), ElapsedSeconds);
	Attributes.Emplace(TEXT("Platform"), FPlatformProperties::IniPlatformName());
	Attributes.Emplace(TEXT("EngineVersion"), FEngineVersion::Current().ToString());
	Attributes.Emplace(TEXT("EngineMode"), FPlatformMisc::GetEngineMode());

	const FString EventName = FString::Printf(TEXT("Editor.Usage.FBX.Export.%s"), *AssetType);
	FEngineAnalytics::GetProvider().RecordEvent(EventName, Attributes);
}
