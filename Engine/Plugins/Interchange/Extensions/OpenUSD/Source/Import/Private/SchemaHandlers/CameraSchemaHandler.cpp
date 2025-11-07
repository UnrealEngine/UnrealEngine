// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "SchemaHandlers/CameraSchemaHandler.h"

#include "InterchangeUsdContext.h"
#include "InterchangeUsdTraversalInfo.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdAttribute.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "InterchangeCameraNode.h"
#include "InterchangeSceneNode.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "USDIncludesEnd.h"

namespace UE::GeomCameraSchemaHandler::Private
{
	using namespace UE::Interchange::USD;

	void ConvertCameraPrim(const UE::FUsdPrim& Prim, UInterchangePhysicalCameraNode* CameraNode)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AddCameraNode)

		// ref. UsdToUnreal::ConvertGeomCamera
		UE::FUsdStage Stage = Prim.GetStage();
		FUsdStageInfo StageInfo{Stage};

		static const FString FocalLengthToken = UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->focalLength);
		static const FString HorizontalApertureToken = UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->horizontalAperture);
		static const FString VerticalApertureToken = UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->verticalAperture);

		if (float FocalLength; UsdUtils::GetAuthoredAttributeValue<float>(Prim, FocalLengthToken, FocalLength))
		{
			FocalLength = UsdToUnreal::ConvertDistance(StageInfo, FocalLength);
			CameraNode->SetCustomFocalLength(FocalLength);
		}

		if (float SensorWidth; UsdUtils::GetAuthoredAttributeValue<float>(Prim, HorizontalApertureToken, SensorWidth))
		{
			SensorWidth = UsdToUnreal::ConvertDistance(StageInfo, SensorWidth);
			CameraNode->SetCustomSensorWidth(SensorWidth);
		}

		if (float SensorHeight; UsdUtils::GetAuthoredAttributeValue<float>(Prim, VerticalApertureToken, SensorHeight))
		{
			SensorHeight = UsdToUnreal::ConvertDistance(StageInfo, SensorHeight);
			CameraNode->SetCustomSensorHeight(SensorHeight);
		}

		// Focus distance and FStop not currently supported
	}
}	 // namespace UE::GeomCameraSchemaHandler::Private

namespace UE::Interchange::USD
{
	const FString& FCameraSchemaHandler::GetHandlerName() const
	{
		const static FString HandlerName = TEXT("CameraHandler");
		return HandlerName;
	}

	const FString& FCameraSchemaHandler::GetTargetSchemaName() const
	{
		const static FString SchemaName = TEXT("Camera");
		return SchemaName;
	}

	bool FCameraSchemaHandler::OnTranslate(
		const UE::FUsdPrim& Prim,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FCameraSchemaHandler::OnTranslate)

		using namespace UE::GeomCameraSchemaHandler::Private;

		const FString NewNodeUid = MakeNodeUid(CameraPrefix + Prim.GetPrimPath().GetString());
		const FString NewNodeName{Prim.GetName().ToString()};
		UInterchangePhysicalCameraNode* AssetNode = AccumulatedInfo.GetOrCreateAssetNode<UInterchangePhysicalCameraNode>(
			*UsdContext.GetNodeContainer(),
			NewNodeUid,
			NewNodeName
		);
		if (!AssetNode)
		{
			return false;
		}

		ConvertCameraPrim(Prim, AssetNode);

		const static TArray<FString> UsdAttributeNames = {
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->focalLength),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->focusDistance),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->fStop),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->horizontalAperture),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->verticalAperture),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->horizontalApertureOffset),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->verticalApertureOffset),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->exposure),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->projection),
			UsdToUnreal::ConvertToken(pxr::UsdGeomTokens->clippingRange)
		};
		AddNodesForAnimatedAttributes(Prim, UsdAttributeNames, AccumulatedInfo, UsdContext);

		UInterchangeBaseNode* SceneNodeBase = AccumulatedInfo.GetOrCreateMainSceneNode(Prim, TraversalInfo, UsdContext);
		if (UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(SceneNodeBase))
		{
			SceneNode->SetCustomAssetInstanceUid(AssetNode->GetUniqueID());
		}

		return true;
	}
}	 // namespace UE::Interchange::USD

#endif	  // USE_USD_SDK
