// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VulkanLoader.h"

#if VULKAN_DYNAMICALLYLOADED
	// Bring functions from VulkanDynamicAPI to VulkanRHI
	#define VK_DYNAMICAPI_TO_VULKANRHI(Type,Func) using VulkanDynamicAPI::Func;

	namespace VulkanRHI
	{
		ENUM_VK_ENTRYPOINTS_ALL(VK_DYNAMICAPI_TO_VULKANRHI);
	}
#else // VULKAN_DYNAMICALLYLOADED
	#error "Statically linked vulkan api must be wrapped!"
#endif // VULKAN_DYNAMICALLYLOADED
