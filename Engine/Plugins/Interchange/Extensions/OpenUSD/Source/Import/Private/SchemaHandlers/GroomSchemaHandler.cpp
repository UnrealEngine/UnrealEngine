// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if USE_USD_SDK

#include "SchemaHandlers/GroomSchemaHandler.h"

#include "InterchangeUsdContext.h"
#include "InterchangeUsdTranslator.h"
#include "InterchangeUsdTraversalInfo.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "UnrealUSDWrapper.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDConversionUtils.h"
#include "USDGroomConversion.h"
#include "UsdWrappers/UsdPrim.h"

#include "Groom/InterchangeGroomPayloadData.h"
#include "InterchangeGroomNode.h"
#include "InterchangeSceneNode.h"

#include "GroomCacheData.h"

namespace UE::Interchange::USD
{
	const FString& FGroomSchemaHandler::GetHandlerName() const
	{
		const static FString HandlerName = TEXT("GroomHandler");
		return HandlerName;
	}

	const FString& FGroomSchemaHandler::GetTargetSchemaName() const
	{
		const static FString SchemaName = TEXT("BasisCurves");
		return SchemaName;
	}

	bool FGroomSchemaHandler::CanHandlePrim(const UE::FUsdPrim& Prim, const UInterchangeUsdContext& UsdContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FGroomSchemaHandler::CanHandlePrim)

		return (Prim.IsA(TEXT("BasisCurves")) || Prim.IsA(TEXT("Xform"))) && Prim.HasAPI(TEXT("GroomAPI"));
	}

	TOptional<bool> FGroomSchemaHandler::CanBeCollapsed(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		return false;
	}

	TOptional<bool> FGroomSchemaHandler::CollapsesChildren(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		return false;
	}

	bool FGroomSchemaHandler::OnTranslate(
		const UE::FUsdPrim& Prim,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FGroomSchemaHandler::OnTranslate)

		// Check if there's any actual groom data
		FGroomAnimationInfo AnimInfo;
		FHairDescription HairDescription;
		if (!UsdToUnreal::ConvertGroomHierarchy(Prim, UsdUtils::GetEarliestTimeCode(), FTransform::Identity, HairDescription, &AnimInfo))
		{
			return false;
		}

		double StageTimeCodesPerSecond = Prim.GetStage().GetTimeCodesPerSecond();
		if (StageTimeCodesPerSecond == 0.0)
		{
			StageTimeCodesPerSecond = 24.0;
		}

		AnimInfo.SecondsPerFrame = static_cast<float>(1 / StageTimeCodesPerSecond);

		const bool bIsValidGroomCache = AnimInfo.IsValid();

		FString PrimPath = Prim.GetPrimPath().GetString();
		FString NewNodeUid = UsdContext.MakeAssetNodeUid(Prim, GroomPrefix);
		FString NewNodeName{Prim.GetName().ToString()};
		UInterchangeGroomNode* AssetNode = AccumulatedInfo.GetOrCreateAssetNode<UInterchangeGroomNode>(
			*UsdContext.GetNodeContainer(), 
			NewNodeUid, 
			NewNodeName
		);
		if (!AssetNode)
		{
			return false;
		}
		UE::Interchange::USD::SetPrimPath(*AssetNode, PrimPath);

		AssetNode->SetPayloadKey(PrimPath, bIsValidGroomCache ? EInterchangeGroomPayLoadType::ANIMATED : EInterchangeGroomPayLoadType::STATIC);

		if (bIsValidGroomCache)
		{
			AssetNode->SetCustomNumFrames(AnimInfo.NumFrames);
			AssetNode->SetCustomStartFrame(AnimInfo.StartFrame);
			AssetNode->SetCustomEndFrame(AnimInfo.EndFrame);
			AssetNode->SetCustomFrameRate(StageTimeCodesPerSecond);

			static_assert((int)EGroomCacheAttributes::None == (int)EInterchangeGroomCacheAttributes::None);
			static_assert((int)EGroomCacheAttributes::Position == (int)EInterchangeGroomCacheAttributes::Position);
			static_assert((int)EGroomCacheAttributes::Width == (int)EInterchangeGroomCacheAttributes::Width);
			static_assert((int)EGroomCacheAttributes::Color == (int)EInterchangeGroomCacheAttributes::Color);

			AssetNode->SetCustomGroomCacheAttributes(static_cast<EInterchangeGroomCacheAttributes>(AnimInfo.Attributes));
		}

		// The entire subtree below the groom prim (BasisCurves, nested Xforms, etc.) was already baked into the
		// HairDescription by ConvertGroomHierarchy, so mark those prims as handled to prevent the traversal from
		// stepping into them and emitting scene nodes (and so, empty actors) for them
		constexpr bool bTraverseInstanceProxies = true;
		for (const UE::FUsdPrim& ChildPrim : Prim.GetFilteredChildren(bTraverseInstanceProxies))
		{
			UsdContext.HandledPrimInfo.FindOrAdd(ChildPrim.GetPrimPath());
		}

		// Display the groom as a standalone actor only if we're loading the matching purpose. Note how we still emit the
		// groom asset node above regardless of purpose, as the groom may need to be bound to a mesh prim of another purpose
		bool bPurposeIsLoaded = true;
		if (UInterchangeUsdTranslatorSettings* Settings = UsdContext.GetTranslatorSettings())
		{
			bPurposeIsLoaded = EnumHasAllFlags(static_cast<EUsdPurpose>(Settings->GeometryPurpose), IUsdPrim::GetPurpose(Prim));
		}

		if (bPurposeIsLoaded)
		{
			UInterchangeBaseNode* SceneNodeBase = AccumulatedInfo.GetOrCreateMainSceneNode(Prim, TraversalInfo, UsdContext);
			if (UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(SceneNodeBase))
			{
				SceneNode->SetCustomAssetInstanceUid(AssetNode->GetUniqueID());
			}
		}

		return true;
	}

	bool FGroomSchemaHandler::OnGetGroomPayloadData(
		const FInterchangeGroomPayloadKey& PayloadKey,
		UInterchangeUsdContext& UsdContext,
		TOptional<UE::Interchange::FGroomPayloadData>& InOutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FGroomSchemaHandler::OnGetGroomPayloadData)

		const FString& PrimPath = PayloadKey.UniqueId;
		UE::FUsdPrim Prim = UsdContext.GetUsdStage().GetPrimAtPath(UE::FSdfPath{*PrimPath});

		FGroomAnimationInfo AnimInfo;
		UE::Interchange::FGroomPayloadData PayloadData;
		const double TimeCode = PayloadKey.Type == EInterchangeGroomPayLoadType::ANIMATED ? PayloadKey.FrameNumber : UsdUtils::GetEarliestTimeCode();

		const bool bSuccess = UsdToUnreal::ConvertGroomHierarchy(Prim, TimeCode, FTransform::Identity, PayloadData.HairDescription, &AnimInfo);

		if (bSuccess && PayloadData.HairDescription.IsValid())
		{
			InOutPayloadData = MoveTemp(PayloadData);
			return true;
		}

		return false;
	}
}	 // namespace UE::Interchange::USD

#endif	  // USE_USD_SDK
