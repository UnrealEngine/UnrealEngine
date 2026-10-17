// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/GeometrySelector.h"
#include "Components/PrimitiveComponent.h"

FGeometryIdentifier FGeometryIdentifier::PrimitiveComponent(UPrimitiveComponent* Component, EObjectType ObjectType)
{
	FGeometryIdentifier Identifier;
	Identifier.TargetType = ETargetType::PrimitiveComponent;
	Identifier.ObjectType = ObjectType;
	Identifier.TargetObject = Component;
	return Identifier;
}
