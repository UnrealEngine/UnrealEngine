// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "SchemaHandlers/MaterialSchemaHandler.h"

#include "USDShadeConversion.h"
#include "UsdWrappers/UsdPrim.h"

namespace UE::Interchange::USD
{
	const FString& FMaterialSchemaHandler::GetTargetSchemaName() const
	{
		const static FString SchemaName = TEXT("Material");
		return SchemaName;
	}

	bool FMaterialSchemaHandler::CanHandlePrim(const UE::FUsdPrim& Prim, const UInterchangeUsdContext& UsdContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialSchemaHandler::CanHandlePrim)

		if (!Prim.IsA(*GetTargetSchemaName()))
		{
			return false;
		}

		return UsdUtils::HasSurfaceOutput(Prim, GetDefaultRenderContexts());
	}
}	 // namespace UE::Interchange::USD

#endif	  // USE_USD_SDK
