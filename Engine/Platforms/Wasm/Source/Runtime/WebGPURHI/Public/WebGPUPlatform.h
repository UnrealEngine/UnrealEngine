// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace wgpu
{
	class Surface;
	class Instance;
}

class FWebGPUPlatform
{
public:
	static wgpu::Surface CreateSurface(wgpu::Instance Instance, void* WindowHandle, const TCHAR* Name);
protected:
};