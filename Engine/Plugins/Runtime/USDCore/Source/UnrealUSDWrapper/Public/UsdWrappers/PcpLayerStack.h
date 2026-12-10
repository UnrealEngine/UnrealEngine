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
	class PcpLayerStack;

	template<typename T>
	class TfRefPtr;

	using PcpLayerStackRefPtr = TfRefPtr<PcpLayerStack>;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FPcpLayerStackIdentifier;
	struct FSdfLayerOffset;
	namespace Internal
	{
		class FPcpLayerStackImpl;
	}

	/**
	 * Minimal pxr::PcpLayerStackRefPtr wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FPcpLayerStack
	{
	public:
		UNREALUSDWRAPPER_API FPcpLayerStack();

		UNREALUSDWRAPPER_API FPcpLayerStack(const FPcpLayerStack& Other);
		UNREALUSDWRAPPER_API FPcpLayerStack(FPcpLayerStack&& Other);
		UNREALUSDWRAPPER_API ~FPcpLayerStack();

		UNREALUSDWRAPPER_API FPcpLayerStack& operator=(const FPcpLayerStack& Other);
		UNREALUSDWRAPPER_API FPcpLayerStack& operator=(FPcpLayerStack&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FPcpLayerStack& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FPcpLayerStack& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::PcpLayerStackRefPtr
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FPcpLayerStack(const pxr::PcpLayerStackRefPtr& InPcpLayerStack);
		UNREALUSDWRAPPER_API explicit FPcpLayerStack(pxr::PcpLayerStackRefPtr&& InPcpLayerStack);
		UNREALUSDWRAPPER_API FPcpLayerStack& operator=(const pxr::PcpLayerStackRefPtr& InPcpLayerStack);
		UNREALUSDWRAPPER_API FPcpLayerStack& operator=(pxr::PcpLayerStackRefPtr&& InPcpLayerStack);

		UNREALUSDWRAPPER_API operator pxr::PcpLayerStackRefPtr&();
		UNREALUSDWRAPPER_API operator const pxr::PcpLayerStackRefPtr&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::PcpLayerStack functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FPcpLayerStackIdentifier GetIdentifier() const;
		UNREALUSDWRAPPER_API TArray<FSdfLayer> GetLayers() const;
		UNREALUSDWRAPPER_API FSdfLayerOffset GetLayerOffsetForLayer(const FSdfLayer& Layer) const;
		UNREALUSDWRAPPER_API FSdfLayerOffset GetLayerOffsetForLayer(const FSdfLayerWeak& Layer) const;
		UNREALUSDWRAPPER_API bool HasLayer(const FSdfLayer& Layer) const;
		UNREALUSDWRAPPER_API bool HasLayer(const FSdfLayerWeak& Layer) const;

	private:
		TUniquePtr<Internal::FPcpLayerStackImpl> Impl;
	};
}	 // namespace UE
