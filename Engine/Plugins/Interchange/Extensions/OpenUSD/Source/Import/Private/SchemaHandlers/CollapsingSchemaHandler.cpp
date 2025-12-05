// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "SchemaHandlers/CollapsingSchemaHandler.h"

#include "InterchangeUsdContext.h"
#include "InterchangeUsdTranslator.h"
#include "InterchangeUsdTraversalInfo.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDPrimConversion.h"
#include "UsdWrappers/UsdAttribute.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdRelationship.h"
#include "UsdWrappers/UsdTyped.h"
#include "UsdWrappers/UsdVariantSets.h"

#include "InterchangeMeshBundleNode.h"
#include "InterchangeSceneNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#define LOCTEXT_NAMESPACE "CollapsingSchemaHandler"

namespace UE::CollapsingSchemaHandler::Private
{
	using namespace UE::Interchange::USD;

	void RecursiveCollapseSceneHierarchy(
		const UE::FUsdPrim& Prim,
		FTraversalInfo TraversalInfo,
		TArray<FTransform> TransformsToMeshBundleRoot,
		TMap<FString, TArray<FTransform>>& CurrentMeshToTransforms,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	);

	void RecursiveCollapsePointInstancer(
		const UE::FUsdPrim& PointInstancerPrim,
		FTraversalInfo TraversalInfo,
		const TArray<FTransform>& TransformsToMeshBundleRoot,
		TMap<FString, TArray<FTransform>>& CurrentMeshToTransforms,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RecursiveCollapsePointInstancer)

		UsdUtils::FUsdPointInstancerInstancesData InstancesData;
		UsdUtils::GetPointInstancerInstancesData(PointInstancerPrim, InstancesData);

		UE::FUsdStage Stage = PointInstancerPrim.GetStage();

		for (const UsdUtils::FUsdPointInstancerInstancesData::FUsdPrototypeInstances& Prototype : InstancesData.Prototypes)
		{
			const FString& PrototypePath = Prototype.PathString;
			const TArray<FTransform>& PrototypeTransforms = Prototype.InstanceTransforms;

			if (UE::FUsdPrim PrototypePrim = Stage.GetPrimAtPath(UE::FSdfPath{*PrototypePath}))
			{
				// TransformsToMeshBundleRoot represents how many times this point instancer has itself been instanced,
				// so here we have to have to produce a sort of cartesian product, so that for every instance of the
				// point instancer, we still track each of its prototype transforms
				TArray<FTransform> CartesianProductTransforms;
				CartesianProductTransforms.Reserve(TransformsToMeshBundleRoot.Num() * PrototypeTransforms.Num());
				for (const FTransform& PointInstancerToMeshBundleRoot : TransformsToMeshBundleRoot)
				{
					for (const FTransform& InstanceToPointInstancer : PrototypeTransforms)
					{
						CartesianProductTransforms.Add(InstanceToPointInstancer * PointInstancerToMeshBundleRoot);
					}
				}

				RecursiveCollapseSceneHierarchy(
					PrototypePrim,
					TraversalInfo,
					CartesianProductTransforms,
					CurrentMeshToTransforms,
					AccumulatedInfo,
					UsdContext
				);
			}
		}
	}

	void RecursiveCollapseSceneHierarchy(
		const UE::FUsdPrim& Prim,
		FTraversalInfo TraversalInfo,
		TArray<FTransform> TransformsToMeshBundleRoot, 	// We may have multiple transforms even for simple Xform prims if we're getting here from a point instancer hierarchy
		TMap<FString, TArray<FTransform>>& CurrentMeshToTransforms,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RecursiveCollapseSceneHierarchy)

		// Reference: RecursivelyCollapseChildMeshes() in USDGeomMeshConversion.cpp

		TraversalInfo.UpdateWithCurrentPrim(Prim);

		// If a prim is invisible its entire subtree must be ignored
		if (!TraversalInfo.bVisible)
		{
			return;
		}

		// Update our transform to root if we can
		FTransform PrimToParentTransform = FTransform::Identity;
		if (Prim.IsA(TEXT("Xformable")))
		{
			bool bResetTransformStack = false;
			UsdToUnreal::ConvertXformable(
				Prim.GetStage(),
				UE::FUsdTyped(Prim),
				PrimToParentTransform,
				UsdUtils::GetEarliestTimeCode(),
				&bResetTransformStack
			);

			if (!PrimToParentTransform.Equals(FTransform::Identity))
			{
				for (FTransform& TransformToMeshBundleRoot : TransformsToMeshBundleRoot)
				{
					TransformToMeshBundleRoot = PrimToParentTransform * TransformToMeshBundleRoot;
				}
			}
		}

		// Do our own thing for PointInstancers because the regular schema handler will stash the prototype
		// instances in scene component nodes, and we won't be spawning any in here
		if (Prim.IsA(TEXT("PointInstancer")))
		{
			RecursiveCollapsePointInstancer(Prim, TraversalInfo, TransformsToMeshBundleRoot, CurrentMeshToTransforms, AccumulatedInfo, UsdContext);
		}
		else
		{
			// Translate and try producing some mesh nodes for this prim
			if (UInterchangeUSDTranslator* CurrentTranslator = UsdContext.GetTranslator())
			{
				const bool bAllowSceneNodeGeneration = false;
				TOptional<FHandlerAccumulatedInfo> PrimAccumulatedInfo = CurrentTranslator->TranslatePrim(Prim, TraversalInfo, bAllowSceneNodeGeneration);

				if (PrimAccumulatedInfo)
				{
					AccumulatedInfo.AppendInfo(PrimAccumulatedInfo.GetValue());

					for (UInterchangeBaseNode* AssetNode : PrimAccumulatedInfo->PrimAssetNodes)
					{
						if (UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(AssetNode))
						{
							CurrentMeshToTransforms.FindOrAdd(MeshNode->GetUniqueID()).Append(TransformsToMeshBundleRoot);
						}
					}
				}
			}

			constexpr bool bTraverseInstanceProxies = true;
			for (const FUsdPrim& ChildPrim : Prim.GetFilteredChildren(bTraverseInstanceProxies))
			{
				RecursiveCollapseSceneHierarchy(
					ChildPrim,
					TraversalInfo,
					TransformsToMeshBundleRoot,
					CurrentMeshToTransforms,
					AccumulatedInfo,
					UsdContext
				);
			}
		}
	}
}

namespace UE::Interchange::USD
{
	const FString& FCollapsingSchemaHandler::GetHandlerName() const
	{
		const static FString HandlerName = TEXT("CollapsingHandler");
		return HandlerName;
	}

	const FString& FCollapsingSchemaHandler::GetTargetSchemaName() const
	{
		const static FString SchemaName = TEXT("Imageable");
		return SchemaName;
	}

	bool FCollapsingSchemaHandler::CanHandlePrim(const UE::FUsdPrim& Prim, const UInterchangeUsdContext& UsdContext) const
	{
		UInterchangeUsdTranslatorSettings* TranslatorSettings = UsdContext.GetTranslatorSettings();
		if (!TranslatorSettings || (!TranslatorSettings->bUsePrimKindsForCollapsing && !TranslatorSettings->bUseSchemaForCollapsing))
		{
			return false;
		}

		return FSchemaHandler::CanHandlePrim(Prim, UsdContext);
	}

	bool FCollapsingSchemaHandler::OnTranslate(
		const UE::FUsdPrim& Prim,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FCollapsingSchemaHandler::OnTranslate)

		using namespace UE::CollapsingSchemaHandler::Private;

		// If we're a collapsing root, create our mesh bundle
		UInterchangeMeshBundleNode* Bundle = nullptr;
		if (FInterchangeUsdInfoCache* InfoCache = UsdContext.GetInterchangeInfoCache())
		{
			if (InfoCache->DoesPathCollapseChildren(Prim.GetPrimPath()) && TraversalInfo.CurrentCollapsedMesh == nullptr)
			{
				UE::FUsdPrim PrototypePrim = UsdUtils::GetPrototypePrim(Prim);
				const FString PrimPath = PrototypePrim.GetPrimPath().GetString();

				// Don't use the prototype prim for the name though, as we don't want our asset named __Prototype_N
				// This is only relevant for collapsed meshes and not other asset types because this is the only case where the
				// asset gets named after the topmost prim (i.e. the instance/prototype prim itself)
				FString NewNodeName{Prim.GetName().ToString()}; 
				FString NewNodeUid = MakeNodeUid(MeshPrefix + PrimPath);

				Bundle = AccumulatedInfo.GetOrCreateAssetNode<UInterchangeMeshBundleNode>(*UsdContext.GetNodeContainer(), NewNodeUid, NewNodeName);
			}
		}

		if (Bundle)
		{
			// Only ever setup our scene node if we can collapse stuff. Otherwise we can just yield the creation of the scene
			// node to the other schema handlers
			UInterchangeBaseNode* SceneNodeBase = AccumulatedInfo.GetOrCreateMainSceneNode(Prim, TraversalInfo, UsdContext);
			if (UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(SceneNodeBase))
			{
				SceneNode->SetCustomAssetInstanceUid(Bundle->GetUniqueID());
			}

			TraversalInfo.CurrentCollapsedMesh = Bundle;

			// Build up our map in here and serialize it into the bundle node only once
			TMap<FString, TArray<FTransform>> CurrentMeshToTransforms;
			{
				TArray<FTransform> TransformsToMeshBundleRoot{FTransform::Identity};

				constexpr bool bTraverseInstanceProxies = true;
				const TArray<FUsdPrim> Children = Prim.GetFilteredChildren(bTraverseInstanceProxies);

				if (Prim.IsA(TEXT("PointInstancer")))
				{
					RecursiveCollapsePointInstancer(
						Prim,
						TraversalInfo,
						TransformsToMeshBundleRoot,
						CurrentMeshToTransforms,
						AccumulatedInfo,
						UsdContext
					);
				}
				else
				{
					for (const FUsdPrim& ChildPrim : Children)
					{
						RecursiveCollapseSceneHierarchy(
							ChildPrim,
							TraversalInfo,
							TransformsToMeshBundleRoot,
							CurrentMeshToTransforms,
							AccumulatedInfo,
							UsdContext
						);
					}
				}

				// Make sure all of our child prims are marked as visited however, even if our recursive functions potentially ignored
				// them, as otherwise the regular translation process will continue stepping into them. Maybe in the future this could be
				// useful, so that we could "partially collapse" a hierarchy. For now it's simpler to just avoid this case however
				for (const FUsdPrim& ChildPrim : Children)
				{
					UsdContext.HandledPrimInfo.FindOrAdd(ChildPrim.GetPrimPath());
				}
			}
			Bundle->SetAllMeshNodesAndTransforms(CurrentMeshToTransforms);
		}

		return true;
	}
}	 // namespace UE::Interchange::USD

#undef LOCTEXT_NAMESPACE

#endif	  // USE_USD_SDK
