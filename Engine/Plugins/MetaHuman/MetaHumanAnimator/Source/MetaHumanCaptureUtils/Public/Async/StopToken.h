// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#define UE_API METAHUMANCAPTUREUTILS_API

class FStopToken
{
public:
	UE_API FStopToken();

	FStopToken(const FStopToken& InOther) = default;
	FStopToken(FStopToken&& InOther) = default;
	FStopToken& operator=(const FStopToken& InOther) = default;
	FStopToken& operator=(FStopToken&& InOther) = default;

	UE_API void RequestStop();
	UE_API bool IsStopRequested() const;

private:

	struct FSharedState
	{
		std::atomic_bool State = false;
	};

	TSharedPtr<FSharedState> SharedState;
};

#undef UE_API
