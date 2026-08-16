// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "JOULECore/Public/Optimizer.h"

#include <map>
#include <string>
#include <vector>

namespace JOULE
{
	struct FJouleVizCapture
	{
		/** When the recording started */
		FDateTime Timestamp = FDateTime::Now();

		/** What the debug panel lists this capture as */
		FString   Label;

		/** Ordered events (served over /events) */
		std::vector<std::string>           Log;

		/** Candidate geometry, GET /cand?key */
		std::map<std::string, std::string> Blobs;

		/** Per-frame binary payloads, GET /bin?id */
		std::map<int, std::string>         Bins;

		FJOULEMesh SourceMesh;

		mutable FCriticalSection LogCs, BlobCs, BinCs;
	};

	class FJouleVizHistory
	{
	public:
		JOULECORE_API static FJouleVizHistory& Get();

		JOULECORE_API void Add(TSharedPtr<FJouleVizCapture> Capture);

		TArray<TSharedPtr<FJouleVizCapture>> GetCaptures() const
		{
			FScopeLock Lock(&Cs);
			return Captures;
		}

		JOULECORE_API void Clear();

		int32 MaxHistory = 32;

		DECLARE_MULTICAST_DELEGATE(FOnChanged);
		FOnChanged OnChanged;

	private:
		FJouleVizHistory() = default;

		void BroadcastChangedOnGameThread();

		mutable FCriticalSection Cs;

		TArray<TSharedPtr<FJouleVizCapture>> Captures;
	};
}
