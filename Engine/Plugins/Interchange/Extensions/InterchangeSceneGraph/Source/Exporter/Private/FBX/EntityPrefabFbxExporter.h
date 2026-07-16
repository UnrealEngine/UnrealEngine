// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Exporters/Exporter.h"
#include "UObject/ObjectMacros.h"

#include "EntityPrefabFbxExporter.generated.h"

/**
 * FBX exporter for UEntityPrefab assets. Auto-discovered by the editor's standard exporter registry, so
 * Asset Actions > Export... offers "FBX File" on any selected EntityPrefab without custom menu wiring.
 *
 * Derives from UExporter (the only registry the editor export menus consult). The serialization is
 * routed through the Interchange node graph: ExportBinary gathers the prefab's meshes into a
 * UInterchangeBaseNodeContainer, then hands the container to ExportToFbx, which runs the Interchange
 * writer (UEntityPrefabFbxWriter).
 */
UCLASS()
class UEntityPrefabFbxExporter : public UExporter
{
	GENERATED_UCLASS_BODY()

	//~ Begin UExporter Interface
	virtual bool SupportsObject(UObject* Object) const override;
	virtual bool ExportBinary(UObject* Object, const TCHAR* Type, FArchive& Ar,
	                          FFeedbackContext* Warn, int32 FileIndex = 0, uint32 PortFlags = 0) override;
	//~ End UExporter Interface
};
