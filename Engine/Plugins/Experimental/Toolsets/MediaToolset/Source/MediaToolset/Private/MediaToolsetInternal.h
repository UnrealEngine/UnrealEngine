// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class UToolCallAsyncResultImage;

namespace UE::MediaToolset::Private
{
	void StartImageRead(const FString& FullPath, UToolCallAsyncResultImage* Result);

	/**
	 * A unit of work the module owns until it finishes, so shutdown can reach it.
	 *
	 * Ticked from the module's own ticker rather than a queued callback, which lets
	 * an unload cancel and drain live work instead of depending on callbacks still
	 * being pumped while the module goes away.
	 */
	class FMediaRequest
	{
	public:
		virtual ~FMediaRequest() = default;
		virtual bool Tick() = 0;
		virtual void Cancel() = 0;
		virtual void Drain() = 0;
	};

	void InitializeRequests();
	bool IsAcceptingRequests();
	void AddRequest(const TSharedRef<FMediaRequest>& Request);
	void ShutdownRequests();
#if WITH_DEV_AUTOMATION_TESTS
	bool AreRequestsIdle();
#endif
}
