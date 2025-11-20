// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaMaterialBridge.h"

#define UE_API AVALANCHESHAPES_API

namespace UE::Ava
{

/** Material Bridge for Motion Design Shape Components */
class FShapeComponentMaterialBridge : public FMaterialBridge
{
protected:
	//~ Begin FMaterialBridge
	UE_API virtual const UStruct* OnGetBridgedType() const override;
	UE_API virtual void OnVisitMaterials(const FMaterialBridgeVisitContext& InContext, TFunctionRef<void(const FMaterialBridgeVisitContext&, UMaterialInterface*)> InFunc, const FVisitOptions& InOptions) const override;
	//~ End FMaterialBridge
};

} // UE::Ava

#undef UE_API
