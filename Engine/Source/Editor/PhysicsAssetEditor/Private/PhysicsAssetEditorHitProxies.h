// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/ICursor.h"
#include "HAL/Platform.h"
#include "HitProxies.h"
#include "PhysicsEngine/ShapeElem.h"

/*-----------------------------------------------------------------------------
   Hit Proxies
-----------------------------------------------------------------------------*/

struct HPhysicsAssetEditorEdBoneProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	int32							BodyIndex;
	EAggCollisionShape::Type		PrimType;
	int32							PrimIndex;

	HPhysicsAssetEditorEdBoneProxy(int32 InBodyIndex, EAggCollisionShape::Type InPrimType, int32 InPrimIndex)
		: HHitProxy(HPP_World, true)
		, BodyIndex(InBodyIndex)
		, PrimType(InPrimType)
		, PrimIndex(InPrimIndex) {}

	virtual EMouseCursor::Type GetMouseCursor() override
	{
		return EMouseCursor::Crosshairs;
	}
};

struct HPhysicsAssetEditorEdCoMProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	int32							BodyIndex;

	HPhysicsAssetEditorEdCoMProxy(const int32 InBodyIndex)
		: HHitProxy(HPP_World, true)
		, BodyIndex(InBodyIndex)
	{}

	virtual EMouseCursor::Type GetMouseCursor() override
	{
		return EMouseCursor::Crosshairs;
	}
};

struct HPhysicsAssetEditorEdConstraintProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	int32							ConstraintIndex;

	HPhysicsAssetEditorEdConstraintProxy(int32 InConstraintIndex)
		: HHitProxy(HPP_Foreground, true)
		, ConstraintIndex(InConstraintIndex) {}

	virtual EMouseCursor::Type GetMouseCursor() override
	{
		return EMouseCursor::Crosshairs;
	}
};

struct HPhysicsAssetEditorEdBoneNameProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	int32			BoneIndex;

	HPhysicsAssetEditorEdBoneNameProxy(int32 InBoneIndex)
		: HHitProxy(HPP_Foreground, true)
		, BoneIndex(InBoneIndex) {}
};
