// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonWriter.h"
#include "WorldPartition/WorldPartitionLog.h"
#include "WorldPartition/WorldPartitionMiniMap.h"
#include "WorldPartition/WorldPartitionMiniMapHelper.h"

static FAutoConsoleCommand ExportMinimapForInsightsCmd(
	TEXT("wp.Editor.ExportMinimapForInsights"),
	TEXT("Export minimap PNG + sidecar JSON for Unreal Insights Spatial Profiler.\n")
	TEXT("Usage: wp.Editor.ExportMinimapForInsights [OutputPath]  (no extension; writes <OutputPath>.png + <OutputPath>.png.json. Default: <ProjectSaved>/Profiling/WorldPartitionMinimaps/<MapName>_<timestamp>)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& InArgs)
	{
		UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!EditorWorld)
		{
			UE_LOGF(LogWorldPartition, Error, "No editor world is currently loaded.");
			return;
		}
		if (EditorWorld->IsGameWorld())
		{
			UE_LOGF(LogWorldPartition, Error, "Cannot export minimap while a game world is active (e.g. PIE).");
			return;
		}

		AWorldPartitionMiniMap* WorldMiniMap = FWorldPartitionMiniMapHelper::GetWorldPartitionMiniMap(EditorWorld, /*bCreateNewMiniMap=*/false);
		if (!WorldMiniMap)
		{
			UE_LOGF(LogWorldPartition, Error, "No World Partition minimap actor found. Run WorldPartitionMiniMapBuilder to generate one.");
			return;
		}

		const FString OutputBasePath = (InArgs.Num() >= 1 && !InArgs[0].IsEmpty()) ? InArgs[0] : FPaths::ProjectSavedDir() / TEXT("Profiling") / TEXT("WorldPartitionMinimaps") / FString::Printf(TEXT("%s_%s"), *FPaths::MakeValidFileName(EditorWorld->GetMapName(), TEXT('_')), *FDateTime::Now().ToString());

		UTexture2D* MiniMapTexture = WorldMiniMap->MiniMapTexture;
		if (!MiniMapTexture)
		{
			UE_LOGF(LogWorldPartition, Error, "Minimap actor exists but has no texture.");
			return;
		}

		const FBox& Bounds = WorldMiniMap->MiniMapWorldBounds;
		if (!Bounds.IsValid || Bounds.GetSize().IsNearlyZero())
		{
			UE_LOGF(LogWorldPartition, Error, "Minimap world bounds are invalid or degenerate.");
			return;
		}

		FImage SourceImage;
		if (!FImageUtils::GetTexture2DSourceImage(MiniMapTexture, SourceImage))
		{
			UE_LOGF(LogWorldPartition, Error, "Failed to extract minimap texture source data.");
			return;
		}

		// SCS_BaseColor capture writes alpha=0 to Source; the AdjustMinAlpha=1 remap is GPU-only so Source readback would produce a transparent PNG.
		FImageCore::SetAlphaOpaque(SourceImage);

		const FString PngPath = OutputBasePath + TEXT(".png");
		if (!FImageUtils::SaveImageByExtension(*PngPath, SourceImage))
		{
			UE_LOGF(LogWorldPartition, Error, "Failed to write PNG to: %ls", *PngPath);
			return;
		}

		// Write sidecar JSON with world bounds (XY only).
		FString JsonContent;
		{
			TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonContent);
			Writer->WriteObjectStart();
			Writer->WriteArrayStart(TEXT("worldBoundsMin"));
			Writer->WriteValue(Bounds.Min.X);
			Writer->WriteValue(Bounds.Min.Y);
			Writer->WriteArrayEnd();
			Writer->WriteArrayStart(TEXT("worldBoundsMax"));
			Writer->WriteValue(Bounds.Max.X);
			Writer->WriteValue(Bounds.Max.Y);
			Writer->WriteArrayEnd();
			Writer->WriteObjectEnd();
			Writer->Close();
		}

		const FString JsonPath = PngPath + TEXT(".json");
		if (!FFileHelper::SaveStringToFile(JsonContent, *JsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOGF(LogWorldPartition, Error, "Failed to write JSON to: %ls", *JsonPath);
			return;
		}

		UE_LOGF(LogWorldPartition, Display, "Minimap exported:");
		UE_LOGF(LogWorldPartition, Display, "  PNG:  %ls (%" INT64_FMT "x%" INT64_FMT ")", *PngPath, SourceImage.GetWidth(), SourceImage.GetHeight());
		UE_LOGF(LogWorldPartition, Display, "  JSON: %ls", *JsonPath);
		UE_LOGF(LogWorldPartition, Display, "  Bounds: Min(%.1f, %.1f) Max(%.1f, %.1f)", Bounds.Min.X, Bounds.Min.Y, Bounds.Max.X, Bounds.Max.Y);
	})
);
