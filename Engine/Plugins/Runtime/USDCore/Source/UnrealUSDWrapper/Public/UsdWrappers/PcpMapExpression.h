// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class PcpMapExpression;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	struct FSdfLayerOffset;
	namespace Internal
	{
		class FPcpMapExpressionImpl;
	}

	/**
	 * Minimal pxr::PcpMapExpression wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FPcpMapExpression
	{
	public:
		UNREALUSDWRAPPER_API FPcpMapExpression();

		UNREALUSDWRAPPER_API FPcpMapExpression(const FPcpMapExpression& Other);
		UNREALUSDWRAPPER_API FPcpMapExpression(FPcpMapExpression&& Other);
		UNREALUSDWRAPPER_API ~FPcpMapExpression();

		UNREALUSDWRAPPER_API FPcpMapExpression& operator=(const FPcpMapExpression& Other);
		UNREALUSDWRAPPER_API FPcpMapExpression& operator=(FPcpMapExpression&& Other);

		// Auto conversion from/to pxr::PcpMapExpression
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FPcpMapExpression(const pxr::PcpMapExpression& InPcpMapExpression);
		UNREALUSDWRAPPER_API explicit FPcpMapExpression(pxr::PcpMapExpression&& InPcpMapExpression);
		UNREALUSDWRAPPER_API FPcpMapExpression& operator=(const pxr::PcpMapExpression& InPcpMapExpression);
		UNREALUSDWRAPPER_API FPcpMapExpression& operator=(pxr::PcpMapExpression&& InPcpMapExpression);

		UNREALUSDWRAPPER_API operator pxr::PcpMapExpression&();
		UNREALUSDWRAPPER_API operator const pxr::PcpMapExpression&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::PcpMapExpression functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API FSdfLayerOffset GetTimeOffset() const;

	private:
		TUniquePtr<Internal::FPcpMapExpressionImpl> Impl;
	};
}	 // namespace UE
