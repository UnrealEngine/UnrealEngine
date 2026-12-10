// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
