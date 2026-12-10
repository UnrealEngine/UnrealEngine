// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START
#include <webgpu/webgpu.h>
THIRD_PARTY_INCLUDES_END

DECLARE_LOG_CATEGORY_EXTERN(LogWebRHI, Log, All);

namespace UE::WebRHI
{
	[[noreturn]] void NotImplemented(const ANSICHAR* Function);

	FString ToString(WGPUStringView View);

	// Holds a UTF-8 copy of a debug name for a descriptor's label
	struct FLabel
	{
		explicit FLabel(const TCHAR* Name)
			: Utf8(Name ? Name : TEXT(""))
		{
		}
		explicit FLabel(FName Name)
			: FLabel(*Name.ToString())
		{
		}
		WGPUStringView View() const
		{
			return { reinterpret_cast<const char*>(Utf8.Get()), size_t(Utf8.Length()) };
		}
		FTCHARToUTF8 Utf8;
	};
}

#define WEBRHI_NOT_IMPLEMENTED() UE::WebRHI::NotImplemented(__FUNCTION__)
