// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdPrim;
	class UsdSkelAnimQuery;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FUsdPrim;

	namespace Internal
	{
		class FUsdSkelAnimQueryImpl;
	}

	/**
	 * Minimal pxr::UsdSkelAnimQuery wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdSkelAnimQuery
	{
	public:
		UNREALUSDWRAPPER_API FUsdSkelAnimQuery();
		UNREALUSDWRAPPER_API FUsdSkelAnimQuery(const FUsdSkelAnimQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelAnimQuery(FUsdSkelAnimQuery&& Other);
		UNREALUSDWRAPPER_API ~FUsdSkelAnimQuery();

		UNREALUSDWRAPPER_API FUsdSkelAnimQuery& operator=(const FUsdSkelAnimQuery& Other);
		UNREALUSDWRAPPER_API FUsdSkelAnimQuery& operator=(FUsdSkelAnimQuery&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdSkelAnimQuery
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdSkelAnimQuery(const pxr::UsdSkelAnimQuery& InUsdSkelAnimQuery);
		UNREALUSDWRAPPER_API explicit FUsdSkelAnimQuery(pxr::UsdSkelAnimQuery&& InUsdSkelAnimQuery);

		UNREALUSDWRAPPER_API operator pxr::UsdSkelAnimQuery&();
		UNREALUSDWRAPPER_API operator const pxr::UsdSkelAnimQuery&() const;
#endif

		// Wrapped pxr::UsdSkelAnimQuery functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool IsValid() const;

		UNREALUSDWRAPPER_API UE::FUsdPrim GetPrim() const;

		UNREALUSDWRAPPER_API bool ComputeBlendShapeWeights(TArray<float>& Weights, TOptional<double> TimeCode = {}) const;

		UNREALUSDWRAPPER_API bool ComputeJointLocalTransforms(TArray<FTransform>& UsdSpaceTransforms, double TimeCode) const;

		UNREALUSDWRAPPER_API bool GetJointTransformTimeSamples(TArray<double>& TimeCodes) const;
		UNREALUSDWRAPPER_API bool GetBlendShapeWeightTimeSamples(TArray<double>& TimeCodes) const;

		UNREALUSDWRAPPER_API TArray<FString> GetJointOrder() const;
		UNREALUSDWRAPPER_API TArray<FString> GetBlendShapeOrder() const;

	private:
		TUniquePtr<Internal::FUsdSkelAnimQueryImpl> Impl;
	};
}	 // namespace UE
