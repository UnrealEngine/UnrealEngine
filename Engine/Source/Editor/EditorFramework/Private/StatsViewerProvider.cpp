// Copyright Epic Games, Inc. All Rights Reserved.

#include "IStatsViewerProvider.h"

namespace
{
	IStatsViewerProvider* GStatsViewerProvider = nullptr;
}

void SetStatsViewerProvider(IStatsViewerProvider* InProvider)
{
	GStatsViewerProvider = InProvider;
}

IStatsViewerProvider* GetStatsViewerProvider()
{
	return GStatsViewerProvider;
}
