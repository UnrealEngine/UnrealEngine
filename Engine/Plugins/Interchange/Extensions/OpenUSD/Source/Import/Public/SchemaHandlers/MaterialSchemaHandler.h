// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if USE_USD_SDK

#include "SchemaHandler.h"

#define UE_API INTERCHANGEOPENUSDIMPORT_API

namespace UE::Interchange::USD
{
	class FMaterialSchemaHandler : public FSchemaHandler
	{
	public:
		UE_API virtual const FString& GetTargetSchemaName() const override;

		/**
		 * Returns the list of render contexts that this handler supports by default.
		 * This is likely to be a single value, such as 'unreal' or 'mtlx'
		 */
		UE_API virtual const TArray<FString>& GetDefaultRenderContexts() const = 0;

		UE_API virtual bool CanHandlePrim(const UE::FUsdPrim& Prim, const UInterchangeUsdContext& UsdContext) const override;
	};
}

#undef UE_API

#endif	  // USE_USD_SDK