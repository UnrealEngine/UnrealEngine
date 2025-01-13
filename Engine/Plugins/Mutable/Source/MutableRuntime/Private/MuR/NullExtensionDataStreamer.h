// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/ExtensionDataStreamer.h"

namespace mu
{

/** A stub implementation that can be used if there's no valid FExtensionDataStreamer */
class NullExtensionDataStreamer : public FExtensionDataStreamer
{
public:
	virtual TSharedPtr<FExtensionData> CloneExtensionData(const TSharedPtr<const FExtensionData>& Source) override;
	virtual TSharedRef<const FExtensionDataLoadHandle> StartLoad(const TSharedPtr<const FExtensionData>& Data, TArray<TSharedPtr<const FExtensionData>>& OutUnloadedConstants) override;

private:
	int32 NextIndex = 0;
};

}
