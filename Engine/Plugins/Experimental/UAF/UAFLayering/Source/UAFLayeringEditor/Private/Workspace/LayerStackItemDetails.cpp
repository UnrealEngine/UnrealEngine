// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayerStackItemDetails.h"

#include "UAFLayeringStyle.h"
#include "UAFStyle.h"

namespace UE::UAF::LayeringEditor
{
const FSlateBrush* ULayerStackItemDetails::GetItemIcon(const FWorkspaceOutlinerItemExport& Export) const
{
	return FUAFLayeringStyle::Get().GetBrush(TEXT("ClassIcon.UAFLayerStack"));
}
	
}
