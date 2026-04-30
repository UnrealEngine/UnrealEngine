// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "SchemaHandlers/GroomBindingSchemaHandler.h"

#include "InterchangeGroomBindingNode.h"
#include "InterchangeSceneNode.h"
#include "InterchangeUsdContext.h"
#include "InterchangeUsdTraversalInfo.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDConversionUtils.h"
#include "USDGeomMeshConversion.h"
#include "USDIntegrationUtils.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdRelationship.h"
#include "UsdWrappers/UsdStage.h"

namespace UE::Interchange::USD
{
	const FString& FGroomBindingSchemaHandler::GetHandlerName() const
	{
		const static FString HandlerName = TEXT("GroomBindingHandler");
		return HandlerName;
	}

	const FString& FGroomBindingSchemaHandler::GetTargetSchemaName() const
	{
		const static FString SchemaName = TEXT("Mesh");
		return SchemaName;
	}

	bool FGroomBindingSchemaHandler::CanHandlePrim(const UE::FUsdPrim& Prim, const UInterchangeUsdContext& UsdContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FGroomBindingSchemaHandler::CanHandlePrim)
		return (Prim.IsA(TEXT("Mesh")) || Prim.IsA(TEXT("SkelRoot"))) && Prim.HasAPI(TEXT("GroomBindingAPI"));
	}

	TOptional<bool> FGroomBindingSchemaHandler::CanBeCollapsed(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		return false;
	}

	TOptional<bool> FGroomBindingSchemaHandler::CollapsesChildren(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		return false;
	}

	bool FGroomBindingSchemaHandler::OnTranslate(
		const UE::FUsdPrim& Prim,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FGroomBindingSchemaHandler::OnTranslate)
		const bool bIsSkinned = static_cast<bool>(TraversalInfo.ClosestParentSkelRootPath) && Prim.HasAPI(TEXT("SkelBindingAPI"));
		const bool bIsMesh = Prim.IsA(TEXT("Mesh"));
		const bool bIsAnimated = UsdUtils::IsAnimatedMesh(Prim);

		if (!bIsSkinned && !(bIsMesh && bIsAnimated))
		{
			return false;
		}

		UE::FUsdPrim PrototypePrim = UsdUtils::GetPrototypePrim(Prim);
		const FString PrimPath = PrototypePrim.GetPrimPath().GetString();

		FString GroomPrimPath;
		if (FUsdRelationship Relationship = Prim.GetRelationship(*UsdToUnreal::ConvertToken(UnrealIdentifiers::UnrealGroomToBind)))
		{
			TArray<FSdfPath> Targets;
			Relationship.GetTargets(Targets);

			if (Targets.Num() > 0)
			{
				// Validate that the target prim is in fact a groom prim
				const FSdfPath& TargetPrimPath = Targets[0];
				FUsdPrim TargetPrim = Prim.GetStage().GetPrimAtPath(TargetPrimPath);
				if (TargetPrim && UsdUtils::PrimHasSchema(TargetPrim, UnrealIdentifiers::GroomAPI))
				{
					GroomPrimPath = TargetPrimPath.GetString();
				}
			}
		}

		if (GroomPrimPath.IsEmpty())
		{
			return false;
		}

		const FString PrototypePrimPath = PrototypePrim.GetPrimPath().GetString();
		const FString NodeUid = MakeNodeUid(GroomBindingPrefix + PrototypePrimPath);
		const FString NodeName{ PrototypePrim.GetName().ToString() + TEXT("_GroomBinding") }; // #ueent_todo: Groom + mesh + _Binding
		bool bCreated = false;
		UInterchangeGroomBindingNode* AssetNode = AccumulatedInfo.GetOrCreateAssetNode<UInterchangeGroomBindingNode>(*UsdContext.GetNodeContainer(), NodeUid, NodeName, &bCreated);
		if (!AssetNode)
		{
			return false;
		}

		FString GroomUid = MakeNodeUid(GroomPrefix + GroomPrimPath);

		if (bIsMesh)
		{
			const FString MeshNodeUid = MakeNodeUid(PrototypePrimPath);
			AssetNode->SetTargetMeshDependencyUid(MeshNodeUid);
		}
		else
		{
			// Find mesh prim under SkelRoot
			TArray<FUsdPrim> Children = Prim.GetChildren();
			for (const FUsdPrim& Child : Children)
			{
				if (Child.GetTypeName() == TEXT("Mesh"))
				{
					const FString MeshNodeUid = MakeNodeUid(Child.GetPrimPath().GetString());
					AssetNode->SetTargetMeshDependencyUid(MeshNodeUid);
					break;
				}
			}

		}

		AssetNode->SetGroomDependencyUid(GroomUid);

		return true;
	}
}
#endif	  // USE_USD_SDK