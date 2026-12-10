// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHICommon.h"

DEFINE_LOG_CATEGORY(LogWebRHI);

namespace UE::WebRHI
{
	void NotImplemented(const ANSICHAR* Function)
	{
		UE_LOGF(LogWebRHI, Error, "%s is not implemented in WebRHI", Function);
		FDebug::AssertFailed("WebRHI: not implemented", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("%hs is not implemented in WebRHI"), Function);
	}

	FString ToString(WGPUStringView View)
	{
		if (!View.data)
		{
			return FString();
		}

		const int32 Length = View.length == WGPU_STRLEN ? FCStringAnsi::Strlen(View.data) : int32(View.length);
		const FUTF8ToTCHAR Converted(View.data, Length);
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}
}
