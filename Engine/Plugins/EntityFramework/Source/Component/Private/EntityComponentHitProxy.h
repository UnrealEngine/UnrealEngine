// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HitProxies.h"

namespace verse
{
class component;
}

/**
 * Hit proxy that routes a viewport click on a rendered primitive back to the owning entity.
 */
struct HEntityComponentHitProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	HEntityComponentHitProxy(verse::component* InComponent) :
		HHitProxy(HPP_World),
		Component(InComponent)
	{
	}

	HEntityComponentHitProxy(verse::component* InComponent, int32 InSectionIndex, int32 InMaterialIndex) :
		HHitProxy(HPP_World),
		Component(InComponent),
		SectionIndex(InSectionIndex),
		MaterialIndex(InMaterialIndex)
	{
	}

	verse::component* Component = nullptr;
	int32 SectionIndex = INDEX_NONE;
	int32 MaterialIndex = INDEX_NONE;

	virtual FTypedElementHandle GetElementHandle() const override;
	virtual EMouseCursor::Type GetMouseCursor() override;
};
