// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityComponentHitProxy.h"

#include "Component.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "GenericPlatform/ICursor.h"

IMPLEMENT_HIT_PROXY(HEntityComponentHitProxy, HHitProxy);

bool HEntityComponentHitProxy::AlwaysAllowsTranslucentPrimitives() const
{
	return false;
}

FTypedElementHandle HEntityComponentHitProxy::GetElementHandle() const
{
#if WITH_EDITOR
	if (Component)
	{
		if (verse::entity* Entity = Component->GetEntity())
		{
			return UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
		}
	}
#endif	// WITH_EDITOR

	return FTypedElementHandle();
}

EMouseCursor::Type HEntityComponentHitProxy::GetMouseCursor()
{
	return EMouseCursor::Crosshairs;
}
