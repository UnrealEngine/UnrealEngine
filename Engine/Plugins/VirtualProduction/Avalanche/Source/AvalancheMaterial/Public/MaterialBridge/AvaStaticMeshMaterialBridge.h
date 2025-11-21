// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaMaterialBridge.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{

/**
 * Material Bridge for Static Meshes
 * Only deals with the Static Mesh's static materials.
 */
class FStaticMeshMaterialBridge : public FMaterialBridge
{
protected:
	//~ Begin FMaterialBridge
	UE_API virtual const UStruct* OnGetBridgedType() const override;
	UE_API virtual EVisitFlow OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<EVisitFlow(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const override;
	//~ End FMaterialBridge
};

} // UE::Ava

#undef UE_API
