// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
