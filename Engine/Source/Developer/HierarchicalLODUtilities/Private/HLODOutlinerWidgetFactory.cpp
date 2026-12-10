// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HLODOutlinerWidgetFactory.h"

namespace
{
	FHLODOutlinerWidgetFactory GHLODOutlinerWidgetFactory;
}

void SetHLODOutlinerWidgetFactory(const FHLODOutlinerWidgetFactory& InFactory)
{
	GHLODOutlinerWidgetFactory = InFactory;
}

const FHLODOutlinerWidgetFactory& GetHLODOutlinerWidgetFactory()
{
	return GHLODOutlinerWidgetFactory;
}
