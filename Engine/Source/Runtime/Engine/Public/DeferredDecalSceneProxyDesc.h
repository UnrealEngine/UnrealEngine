// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// HEADER_UNIT_SKIP - Deprecated

#pragma once

#include "Decals/DecalDesc.h"
#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "DeferredDecalSceneProxyDesc.h is deprecated, include Decals/DecalDesc.h and use FDecalDesc instead.")

/** The former name of FDecalDesc. Derived rather than an alias so that existing forward declarations keep compiling. */
struct UE_DEPRECATED(6.0, "FDeferredDecalSceneProxyDesc has been renamed to FDecalDesc, see Decals/DecalDesc.h.") FDeferredDecalSceneProxyDesc : public FDecalDesc
{
	using FDecalDesc::FDecalDesc;

	FDeferredDecalSceneProxyDesc() = default;
	FDeferredDecalSceneProxyDesc(const FDecalDesc& InDecalDesc)
		: FDecalDesc(InDecalDesc)
	{
	}
};
