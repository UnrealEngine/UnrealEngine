// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/NullExtensionDataStreamer.h"

#include "MuR/ExtensionData.h"
#include "Templates/SharedPointer.h"

namespace mu
{

TSharedPtr<FExtensionData> NullExtensionDataStreamer::CloneExtensionData(const TSharedPtr<const FExtensionData>& Source)
{
	// Note that these appear to be valid and should be good enough for testing, but they won't be
	// usable since we're not copying the actual data pointed to by Source.

	TSharedPtr<FExtensionData> Result = MakeShared<FExtensionData>();
	Result->Index = NextIndex;
	NextIndex++;
	Result->Origin = FExtensionData::EOrigin::Runtime;

	return Result;
}

TSharedRef<const FExtensionDataLoadHandle> NullExtensionDataStreamer::StartLoad(const TSharedPtr<const FExtensionData>& Data, TArray<TSharedPtr<const FExtensionData>>& OutUnloadedConstants)
{
	OutUnloadedConstants.Reset();

	TSharedRef<FExtensionDataLoadHandle> Result = MakeShared<FExtensionDataLoadHandle>();
	Result->Data = Data;
	Result->LoadState = FExtensionDataLoadHandle::ELoadState::FailedToLoad;

	return Result;
}

}
