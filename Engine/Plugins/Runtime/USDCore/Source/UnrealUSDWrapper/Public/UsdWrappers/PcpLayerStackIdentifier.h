// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "UsdWrappers/ForwardDeclarations.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class PcpLayerStackIdentifier;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	namespace Internal
	{
		class FPcpLayerStackIdentifierImpl;
	}

	/**
	 * Minimal pxr::PcpLayerStackIdentifier wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FPcpLayerStackIdentifier
	{
	public:
		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier();

		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier(const FPcpLayerStackIdentifier& Other);
		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier(FPcpLayerStackIdentifier&& Other);
		UNREALUSDWRAPPER_API ~FPcpLayerStackIdentifier();

		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier& operator=(const FPcpLayerStackIdentifier& Other);
		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier& operator=(FPcpLayerStackIdentifier&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FPcpLayerStackIdentifier& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FPcpLayerStackIdentifier& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::PcpLayerStackIdentifier
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FPcpLayerStackIdentifier(const pxr::PcpLayerStackIdentifier& InPcpLayerStackIdentifier);
		UNREALUSDWRAPPER_API explicit FPcpLayerStackIdentifier(pxr::PcpLayerStackIdentifier&& InPcpLayerStackIdentifier);
		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier& operator=(const pxr::PcpLayerStackIdentifier& InPcpLayerStackIdentifier);
		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier& operator=(pxr::PcpLayerStackIdentifier&& InPcpLayerStackIdentifier);

		UNREALUSDWRAPPER_API operator pxr::PcpLayerStackIdentifier&();
		UNREALUSDWRAPPER_API operator const pxr::PcpLayerStackIdentifier&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::PcpLayerStackIdentifier functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FSdfLayerWeak RootLayer() const;
		UNREALUSDWRAPPER_API FSdfLayerWeak SessionLayer() const;

	private:
		TUniquePtr<Internal::FPcpLayerStackIdentifierImpl> Impl;
	};
}	 // namespace UE
