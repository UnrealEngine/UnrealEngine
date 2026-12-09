// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "JOULE/Optimizer.h"

#include <map>
#include <string>
#include <vector>

namespace JOULE
{
	struct FVizSink;

	struct FJouleVizCapture
	{
		/** When the recording started */
		FDateTime Timestamp = FDateTime::Now();

		/** What the host lists this capture as */
		FString Label;

		/** Ordered events */
		std::vector<std::string> Log;

		/** Candidate geometry by key */
		std::map<std::string, std::string> Blobs;

		/** Per-frame binary payloads by id */
		std::map<int, std::string> Bins;

		/** The mesh the recorded run was given */
		FJOULEMesh SourceMesh;

		mutable FCriticalSection LogCs, BlobCs, BinCs;
	};

	/** A sink that records every event, blob and bin into the capture */
	JOULECORE_API TSharedRef<FVizSink> MakeCaptureSink(TSharedRef<FJouleVizCapture> Capture);
}
