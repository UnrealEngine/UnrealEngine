// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityComponentHitProxy.h"

#include "Component.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "GenericPlatform/ICursor.h"

IMPLEMENT_HIT_PROXY(HEntityComponentHitProxy, HHitProxy);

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
