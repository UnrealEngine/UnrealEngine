// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::Kimodo
{
	// Composes the request file paths inside an exchange directory. A ticking caller keeps the result
	// alongside the directory, which is fixed for the worker's lifetime.
	void MakeCorrectionRequestPaths(const FString& ExchangeDir, FString& OutRequestManifestPath, FString& OutRequestBlobPath);

	// Services a pending motion-correction request the out-of-process inference worker wrote into
	// its exchange directory (see FAnimGenOfflineModule::GetWorkerExchangeDir). The worker cannot
	// reach the native correction directly, so it writes a manifest plus a float blob and blocks
	// until the editor writes the corrected arrays back. Called from
	// UKimodoPoseGeneratorEditor::TickInference on the game thread. Returns true when a request was serviced.
	bool ServiceWorkerCorrectionRequests(const FString& ExchangeDir, const FString& RequestManifestPath,
	                                     const FString& RequestBlobPath);

	// Composes the request paths on every call, for callers that do not run per tick.
	bool ServiceWorkerCorrectionRequests(const FString& ExchangeDir);
}
