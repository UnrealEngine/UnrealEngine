// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "SchemaHandlers/UnrealMaterialSchemaHandler.h"

#include "InterchangeTexture2DNode.h"
#include "InterchangeUsdContext.h"
#include "InterchangeUsdTranslator.h"
#include "InterchangeUsdTraversalInfo.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDConversionUtils.h"
#include "USDShadeConversion.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "InterchangeMaterialInstanceNode.h"
#include "InterchangeMaterialReferenceNode.h"
#include "InterchangeSceneNode.h"
#include "InterchangeShaderGraphNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "UDIMUtilities.h"

namespace UE::Interchange::USD
{
	const FString& FUnrealMaterialSchemaHandler::GetHandlerName() const
	{
		const static FString HandlerName = TEXT("UnrealMaterialHandler");
		return HandlerName;
	}

	const FString& FUnrealMaterialSchemaHandler::GetTargetSchemaName() const
	{
		const static FString SchemaName = TEXT("Material");
		return SchemaName;
	}

	bool FUnrealMaterialSchemaHandler::CanHandlePrim(const UE::FUsdPrim& Prim, const UInterchangeUsdContext& UsdContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FUnrealMaterialSchemaHandler::CanHandlePrim)

		if (!Prim.IsA(TEXT("Material")))
		{
			return false;
		}

		UInterchangeUsdTranslatorSettings* Settings = UsdContext.GetTranslatorSettings();
		if (!Settings || Settings->RenderContext != UnrealIdentifiers::UnrealRenderContext)
		{
			return false;
		}

		return UsdUtils::HasSurfaceOutput(Prim, UnrealIdentifiers::UnrealRenderContext);
	}

	bool FUnrealMaterialSchemaHandler::OnTranslate(
		const UE::FUsdPrim& Prim,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FUnrealMaterialSchemaHandler::OnTranslate)

		UInterchangeBaseNodeContainer* NodeContainer = UsdContext.GetNodeContainer();
		if (!NodeContainer)
		{
			return {};
		}

		const FString PrimPath = UsdUtils::GetPrototypePrimPath(Prim).GetString();
		FString MaterialPrimName = Prim.GetName().ToString();
		FString NewNodeUid = MaterialPrefix + PrimPath;
		FString NewNodeName = MaterialPrimName;
		UInterchangeMaterialReferenceNode* AssetNode = AccumulatedInfo.GetOrCreateAssetNode<UInterchangeMaterialReferenceNode>(
			*UsdContext.GetNodeContainer(),
			NewNodeUid,
			NewNodeName
		);
		if (!AssetNode)
		{
			return false;
		}

		// If this material has an unreal surface output and we're in the unreal render context, just emit a material reference,
		// as we never want this to become a UMaterial / UMaterialInstance anyway.
		//
		// We could just early out here completely and not emit anything, as we also emit the material reference node on-demand, whenever
		// we parse an actual material assignment from a Mesh. The user may have custom pipelines that expect to find these though,
		// even if no mesh is actually using the materials
		TOptional<FString> UnrealContentPath = UsdUtils::GetUnrealSurfaceOutput(Prim);
		if (UnrealContentPath.IsSet())
		{
			AssetNode->SetCustomContentPath(UnrealContentPath.GetValue());
		}

		return true;
	}
}	 // namespace UE::Interchange::USD

#endif	  // USE_USD_SDK
