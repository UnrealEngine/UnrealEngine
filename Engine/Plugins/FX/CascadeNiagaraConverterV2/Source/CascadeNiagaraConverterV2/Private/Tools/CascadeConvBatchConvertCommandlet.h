// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "CascadeConvBatchConvertCommandlet.generated.h"

struct FCascadeConvConversionReport;
class UNiagaraSystem;

/**
 * Batch-converts Cascade particle systems to Niagara, writes a report of everything that was skipped or
 * didn't convert (report.json + report.md), and optionally saves the converted assets and/or renders
 * side-by-side screenshots of the Cascade original vs the Niagara result for an automated review loop.
 *
 * Usage:
 *   UnrealEditor-Cmd <project> -run=CascadeConvBatchConvert -Assets=/Game/FX/A.A,/Game/FX/B.B [flags]
 *   UnrealEditor-Cmd <project> -run=CascadeConvBatchConvert -AssetDir=/Game/FX [flags]
 *   UnrealEditor-Cmd <project> -run=CascadeConvBatchConvert -AssetsFile=<one object path per line> [flags]
 *
 * Returns nonzero if any asset fails to load, convert, compile or save.
 *
 * Flags:
 *   -Save                     Save materials and Niagara assets only for successful conversions (default: in-memory only).
 *                             With UpdateExisting, an unsuccessful conversion after changing a shared material stops
 *                             further conversions; remaining assets are listed as skipped in both reports.
 *   -MaterialUsagePolicy=P    CreateCopies (default), UpdateExisting (changes shared assets), or Preserve (report missing usage).
 *                             Preserve and CreateCopies continue reporting subsequent assets after failures.
 *   -RandomParameterMode=M    IgnoreAndWarn (default), LowWithMarkerValue or LowWithBoolGate (Scalar/Vector Rand parameters).
 *   -SkelMesh=P               Spawn skeletal mesh P and bind it to both sides' bone/socket and vert/surface actor parameters.
 *                             P = Generate builds a mesh per system carrying every bone and socket the system lists.
 *   -GpuAsCpu                 Simulate the Cascade side's GPU emitters on the CPU so their attributes can be compared.
 *   -OwnerScale=S | X,Y,Z     Scale both components. Cascade sizes are reported times the scale, as its renderers draw them.
 *   -IgnoreOwnerScale         Convert with the Ignore owner scale mode instead of emulating Cascade.
 *   -OwnerLocation=X,Y,Z      Place both components here. By default each asset gets its own location and yaw, seeded by its path.
 *   -OwnerRotation=P,Y,R      Rotate both components (pitch, yaw, roll in degrees).
 *   -AtOrigin                 Place both components at the origin (unless -OwnerLocation/-OwnerRotation are given).
 *   -Capture                  Render screenshot pairs (REQUIRES -AllowCommandletRendering, no -nullrhi).
 *   -CaptureInterval=N        Capture every N ticks (default 5).
 *   -CaptureSize=N            Width and height of each side's screenshot in pixels (default 512).
 *   -CaptureFrames=N          Number of ticks to simulate (default 120); or -CaptureSeconds=T.
 *   -Attributes               Write per-emitter particle attribute stats (min/p10/mean/p90/max) for both sides to attributes.json.
 *   -AttributeInterval=N      Sample attributes every N ticks (default 2).
 *   -NoImages                 Skip writing screenshot PNGs.
 *   -FrameRate=30            Tick rate used for both simulation delta and CaptureSeconds.
 *   -OutDir=<path>            Output directory (default <project>/Saved/CascadeConvReports).
 */
UCLASS()
class UCascadeConvBatchConvertCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;

#if WITH_DEV_AUTOMATION_TESTS
	/** NiagaraSystem must be a valid converted system. */
	static bool SaveConvertedAssetsForTest(UNiagaraSystem* NiagaraSystem, FCascadeConvConversionReport& Report,
		TFunctionRef<bool(UPackage*, UObject*, const FString&)> WritePackage);
#endif
};
