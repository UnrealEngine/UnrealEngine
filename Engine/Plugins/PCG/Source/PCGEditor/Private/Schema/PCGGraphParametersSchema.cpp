// Copyright Epic Games, Inc. All Rights Reserved.

#include "Schema/PCGGraphParametersSchema.h"

bool UPCGGraphParametersSchema::SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const
{
	return ContainerType == EPinContainerType::None || ContainerType == EPinContainerType::Array || ContainerType == EPinContainerType::Set;
}
