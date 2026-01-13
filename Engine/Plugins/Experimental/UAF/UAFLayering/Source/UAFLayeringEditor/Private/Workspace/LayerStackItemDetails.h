// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IWorkspaceOutlinerItemDetails.h"

namespace UE::UAF::LayeringEditor
{
class ULayerStackItemDetails : public UE::Workspace::IWorkspaceOutlinerItemDetails
{
public:
	virtual const FSlateBrush* GetItemIcon(const FWorkspaceOutlinerItemExport& Export) const override;
};
}

