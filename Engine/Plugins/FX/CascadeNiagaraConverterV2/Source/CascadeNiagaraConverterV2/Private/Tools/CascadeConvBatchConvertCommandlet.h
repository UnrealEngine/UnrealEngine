// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "CascadeConvBatchConvertCommandlet.generated.h"

/**
 * Batch-converts Cascade particle systems to Niagara, writes a report of everything that was skipped or
 * didn't convert (report.json + report.md), and optionally saves the converted assets and/or renders
 * side-by-side screenshots of the Cascade original vs the Niagara result for an automated review loop.
 *
 * Usage:
 *   UnrealEditor-Cmd <project> -run=CascadeConvBatchConvert -Assets=/Game/FX/A.A,/Game/FX/B.B [flags]
 *   UnrealEditor-Cmd <project> -run=CascadeConvBatchConvert -AssetDir=/Game/FX [flags]
 *
 * Flags:
 *   -Save                     Save the converted Niagara assets to disk (default: in-memory only).
 *   -Capture                  Render screenshot pairs (REQUIRES -AllowCommandletRendering, no -nullrhi).
 *   -CaptureInterval=N        Capture every N ticks (default 5).
 *   -CaptureFrames=N          Number of ticks to simulate (default 120); or -CaptureSeconds=T.
 *   -FrameRate=30             Tick rate used for both simulation delta and CaptureSeconds.
 *   -OutDir=<path>            Output directory (default <project>/Saved/CascadeConvReports).
 */
UCLASS()
class UCascadeConvBatchConvertCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
