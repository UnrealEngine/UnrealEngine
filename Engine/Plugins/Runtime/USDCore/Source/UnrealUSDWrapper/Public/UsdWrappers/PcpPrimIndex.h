// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class PcpPrimIndex;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FPcpNodeRef;
	namespace Internal
	{
		class FPcpPrimIndexImpl;
	}

	/**
	 * Minimal pxr::PcpPrimIndex wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FPcpPrimIndex
	{
	public:
		UNREALUSDWRAPPER_API FPcpPrimIndex();

		UNREALUSDWRAPPER_API FPcpPrimIndex(const FPcpPrimIndex& Other);
		UNREALUSDWRAPPER_API FPcpPrimIndex(FPcpPrimIndex&& Other);
		UNREALUSDWRAPPER_API ~FPcpPrimIndex();

		UNREALUSDWRAPPER_API FPcpPrimIndex& operator=(const FPcpPrimIndex& Other);
		UNREALUSDWRAPPER_API FPcpPrimIndex& operator=(FPcpPrimIndex&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::PcpPrimIndex
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FPcpPrimIndex(const pxr::PcpPrimIndex& InPcpPrimIndex);
		UNREALUSDWRAPPER_API explicit FPcpPrimIndex(pxr::PcpPrimIndex&& InPcpPrimIndex);
		UNREALUSDWRAPPER_API FPcpPrimIndex& operator=(const pxr::PcpPrimIndex& InPcpPrimIndex);
		UNREALUSDWRAPPER_API FPcpPrimIndex& operator=(pxr::PcpPrimIndex&& InPcpPrimIndex);

		UNREALUSDWRAPPER_API operator pxr::PcpPrimIndex&();
		UNREALUSDWRAPPER_API operator const pxr::PcpPrimIndex&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::PcpPrimIndex functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool IsValid() const;
		UNREALUSDWRAPPER_API FPcpNodeRef GetRootNode() const;
		UNREALUSDWRAPPER_API FString DumpToString(bool bIncludeInheritOriginInfo = true, bool bIncludeMaps = true) const;

	private:
		TUniquePtr<Internal::FPcpPrimIndexImpl> Impl;
	};
}	 // namespace UE
