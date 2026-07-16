// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "IDetailCustomization.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class IDetailLayoutBuilder;

/**
 * IDetailCustomization installed on the node details panel of FDataflowEditorToolkit.
 *
 * The snapshot list itself is rendered by SDataflowSnapshotPanel, which lives outside
 * this details view's IsEnabled cascade. This customization is responsible only for:
 *  - hiding the node-owned `Snapshots` property and the `Override` / `ClearOverride`
 *    function-property buttons that are now driven from the node graph overlay; and
 *  - displaying a small "override active" notice in the Snapshots category so the user
 *    can correlate the details view state with the panel below.
 */
class FDataflowSnapshotCustomization : public IDetailCustomization
{
public:
	DATAFLOWNODES_API FDataflowSnapshotCustomization(
		TWeakObjectPtr<UObject> InWeakBoundAsset,
		FGuid                   InNodeGuid);

	DATAFLOWNODES_API ~FDataflowSnapshotCustomization();

	//~ Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization interface

private:
	TWeakObjectPtr<UObject> WeakBoundAsset;
	FGuid NodeGuid;
};

#endif // WITH_EDITOR
