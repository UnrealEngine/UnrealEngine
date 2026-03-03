// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/SubclassOf.h"
#include "UAF/UAFAssetData.h"

#include "UAFControlRigAssetData.generated.h"

class UControlRig;

USTRUCT(DisplayName="Control Rig Asset")
struct FUAFGraphFactoryAsset_ControlRig : public FUAFGraphFactoryAsset
{
	GENERATED_BODY()
	FUAFGraphFactoryAsset_ControlRig(const TSubclassOf<UControlRig>& InControlRigClass) : ControlRigClass(InControlRigClass) {}
	FUAFGraphFactoryAsset_ControlRig() = default;

	virtual bool Validate() const override;
	
	virtual void GetObjectReferences(TArray<const UObject*>& OutReferencedObjects) const override;

	UPROPERTY(EditAnywhere, Category = ControlRig)
	TSubclassOf<UControlRig> ControlRigClass;
};
