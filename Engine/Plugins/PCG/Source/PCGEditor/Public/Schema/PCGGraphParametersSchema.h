// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyBagDetails.h"

#include "PCGGraphParametersSchema.generated.h"

/**
 * Specific property bag schema to allow only arrays and set as containers.
 */
UCLASS(MinimalAPI)
class UPCGGraphParametersSchema : public UPropertyBagSchema
{
	GENERATED_BODY()
public:
	PCGEDITOR_API virtual bool SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const override;
};