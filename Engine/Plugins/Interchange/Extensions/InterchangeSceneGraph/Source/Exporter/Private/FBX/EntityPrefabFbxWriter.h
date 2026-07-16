// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InterchangeWriterBase.h"

#include "EntityPrefabFbxWriter.generated.h"

/**
 * Interchange writer that serializes a prefab export node graph to FBX.
 *
 * Export() is fully driven by the UInterchangeBaseNodeContainer alone: it reads the destination file
 * path and automated flag from the container's root export-info node, then serializes the scene/mesh
 * nodes to FBX via ULevelExporterFBX (building a transient world of mesh proxy actors).
 */
UCLASS()
class UEntityPrefabFbxWriter : public UInterchangeWriterBase
{
	GENERATED_BODY()

public:
	//~ Begin UInterchangeWriterBase Interface
	virtual bool Export(UInterchangeBaseNodeContainer* BaseNodeContainer) const override;
	//~ End UInterchangeWriterBase Interface
};

namespace UE::Interchange::Exporter
{
	/**
	 * Shared export entry point used by every menu path (Asset Actions > Export..., File > Export All,
	 * File > Export Selected, and the actor context menu): stamp the destination file + automated flag
	 * onto the already-gathered node container's root node, then run UEntityPrefabFbxWriter on it.
	 */
	bool ExportToFbx(UInterchangeBaseNodeContainer* Container, const FString& FilePath, bool bAutomated);
}
