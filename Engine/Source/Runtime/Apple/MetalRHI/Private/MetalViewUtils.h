// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetalResources.h"

// Translation from RHI view descriptions to Metal view objects, shared by the SRV / UAV view classes and descriptor ranges.
namespace UE::MetalViewUtils
{
	// SurfaceOverride, when set, replaces a texture SRV's resource.
	// The returned view data is empty for null views (e.g. zero sized buffers).
	FMetalResourceViewBase::FViewData TranslateSRV(FMetalDevice& Device, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc, FMetalSurface* SurfaceOverride);
	FMetalResourceViewBase::FViewData TranslateUAV(FMetalDevice& Device, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc);
}
