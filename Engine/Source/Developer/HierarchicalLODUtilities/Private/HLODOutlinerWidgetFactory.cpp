// Copyright Epic Games, Inc. All Rights Reserved.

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
