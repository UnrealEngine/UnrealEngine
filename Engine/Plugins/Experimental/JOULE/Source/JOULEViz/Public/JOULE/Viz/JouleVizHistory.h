// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace JOULE
{
	struct FJOULEMesh;
	struct FJouleVizCapture;
	struct FVizSink;

	class FJouleVizHistory
	{
	public:
		DECLARE_MULTICAST_DELEGATE(FOnChanged);

		JOULEVIZ_API void Add(TSharedPtr<FJouleVizCapture> Capture);

		JOULEVIZ_API void Clear();

		JOULEVIZ_API const TArray<TSharedPtr<FJouleVizCapture>>& GetCaptures() const;

		/** Oldest captures are dropped past this count */
		int32 MaxHistory = 32;

		/** Broadcast synchronously after every Add and Clear */
		FOnChanged OnChanged;

	private:
		/** Captures in arrival order */
		TArray<TSharedPtr<FJouleVizCapture>> Captures;
	};

	/** Registers a new capture with the module's history from any thread and returns the sink to record the run into */
	JOULEVIZ_API TSharedRef<FVizSink> RecordRun(const FString& Label, const FJOULEMesh& SourceMesh);
}
