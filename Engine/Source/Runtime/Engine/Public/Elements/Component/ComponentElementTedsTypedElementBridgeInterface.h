// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Elements/Interfaces/TedsTypedElementBridgeInterface.h"

#include "ComponentElementTedsTypedElementBridgeInterface.generated.h"

UCLASS(MinimalAPI)
class UComponentElementTedsTypedElementBridgeInterface : public UObject, public ITedsTypedElementBridgeInterface
{
	GENERATED_BODY()

public:
	virtual FTedsRowHandle GetRowHandle(const FTypedElementHandle& InElementHandle) const override;
};
