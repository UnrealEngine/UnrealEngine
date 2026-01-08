// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPlantDescription.h"

#include "Engine/StaticMesh.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveDrawInterface.h"
#include "MeshDescription.h"
#include "MeshElementCollector.h"

FPVBranchHierarchyDescription::EValidateHierarchyResult FPVBranchHierarchyDescription::ValidateHierarchy() const
{
	if (!Branches.IsValidIndex(RootBranchIndex))
	{
		return EValidateHierarchyResult::InvalidRootBranchIndex;
	}
	
	if (Branches[RootBranchIndex].ParentBranchIndex != INDEX_NONE)
	{
		return EValidateHierarchyResult::InvalidRootBranchParentIndex;
	}
	
	for (int32 BranchIndex = 0; BranchIndex < Branches.Num(); BranchIndex++)
	{
		const FPVBranchDescription& Branch = Branches[BranchIndex];
		if (Branch.BranchIndex != BranchIndex)
		{
			return EValidateHierarchyResult::BranchIndexMismatch;
		}
		
		if (Branch.ParentBranchIndex != INDEX_NONE
			&& !Branches.IsValidIndex(Branch.ParentBranchIndex))
		{
			return EValidateHierarchyResult::InvalidParentBranchIndex;
		}
		
		if (Branch.ParentBranchIndex == INDEX_NONE
			&& RootBranchIndex != Branch.BranchIndex)
		{
			return EValidateHierarchyResult::InvalidRootBranchIndex;
		}
		
		for (int32 ChildBranchIndex : Branch.ChildBranchIndices)
		{
			if (!Branches.IsValidIndex(ChildBranchIndex))
			{
				return EValidateHierarchyResult::InvalidChildBranchIndex;
			}
		}
		
		for (int32 PointIndex : Branch.PointIndices)
		{
			if (!Points.IsValidIndex(PointIndex))
			{
				return EValidateHierarchyResult::InvalidPointIndex; 
			}
		}
	}

	TSet<int32> FoundBranches;
	FoundBranches.Reserve(Branches.Num());

	const TFunction<bool(int32)> WalkHierarchyRecursive = [&](int32 BranchIndex)->bool
	{
		bool bAlreadyAdded = false;
		FoundBranches.Add(BranchIndex, &bAlreadyAdded);

		if (bAlreadyAdded)
		{
			return false;
		}

		for (int32 ChildIndex : Branches[BranchIndex].ChildBranchIndices)
		{
			if (!WalkHierarchyRecursive(ChildIndex))
			{
				return false;
			}
		}

		return true;
	};

	if (!WalkHierarchyRecursive(RootBranchIndex))
	{
		return EValidateHierarchyResult::CircularHierarchy;
	}

	if (FoundBranches.Num() != Branches.Num())
	{
		return EValidateHierarchyResult::DisjointedHierarchy;
	}

	return EValidateHierarchyResult::Success;
}

FPrimitiveSceneProxy* UPVPlantDescriptionVisualizationComponent::CreateSceneProxy()
{
	class FPVPlantDescriptionSceneProxy final : public FPrimitiveSceneProxy
	{
	private:
		const FPVPlantDescription PlantDescription;
		TArray<FMeshDescription> FoliageMeshDescriptions;
	public:
		FPVPlantDescriptionSceneProxy(const UPVPlantDescriptionVisualizationComponent* InComponent)
			: FPrimitiveSceneProxy(InComponent)
			, PlantDescription(InComponent->PlantDescriptionDataAsset ? InComponent->PlantDescriptionDataAsset->PlantDescription : FPVPlantDescription())
		{
			for (TObjectPtr<UStaticMesh> FoliageMesh : PlantDescription.Foliage.FoliageMeshes)
			{
				FMeshDescription& MeshDescription = FoliageMeshDescriptions.AddDefaulted_GetRef();

				if (FoliageMesh)
				{
					if (FMeshDescription* FoliageMeshDescription = FoliageMesh->GetMeshDescription(0))
					{
						MeshDescription = *FoliageMeshDescription;
					}
				}
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance ViewRelevance;
			ViewRelevance.bDrawRelevance = IsShown(View);
			ViewRelevance.bDynamicRelevance = true;
			ViewRelevance.bSeparateTranslucency = ViewRelevance.bNormalTranslucency = true;
			return ViewRelevance;
		}

		static void DrawDebugCircle(FPrimitiveDrawInterface* PDI, const FVector& Center, const FQuat& Rotation, float Radius, int32 Segments, const FColor& Color, uint8 DepthPriority, float Thickness = 0.f)
		{
			Segments = FMath::Max(Segments, 4);
			const float AngleStep = 2.f * UE_PI / float(Segments);

			float Angle = 0.f;
			while (Segments--)
			{
				const FVector Vertex1 = Center + Radius * Rotation.RotateVector(FVector(0, FMath::Cos(Angle), 0) + FVector(0, 0, FMath::Sin(Angle)));
				Angle += AngleStep;
				const FVector Vertex2 = Center + Radius * Rotation.RotateVector(FVector(0, FMath::Cos(Angle), 0) + FVector(0, 0, FMath::Sin(Angle)));
				PDI->DrawLine(Vertex1, Vertex2, Color, DepthPriority, Thickness);
			}
		}

		void DrawBranchHierarchy(FPrimitiveDrawInterface* PDI) const
		{
			const static TFunction<void(FPrimitiveDrawInterface*, const FPVBranchHierarchyDescription&, int32, int32)> DrawBranchesRecursive = 
				[](FPrimitiveDrawInterface* PDI, const FPVBranchHierarchyDescription& BranchHierarchy, int32 BranchIndex, int32 Depth)
			{
				const FPVBranchDescription& Branch = BranchHierarchy.Branches[BranchIndex];

				const FLinearColor DrawColor = FLinearColor::MakeRandomSeededColor(BranchIndex);

				for (int32 i = 0; i < Branch.PointIndices.Num(); ++i)
				{
					const int32 PointIndex = Branch.PointIndices[i];
					const FVector3f& Point = BranchHierarchy.Points[PointIndex];

					PDI->DrawPoint(FVector(Point), DrawColor, 10.f, SDPG_Foreground);

					if (i != 0)
					{
						if (BranchHierarchy.PointsRadii.IsValidIndex(PointIndex) && BranchHierarchy.PointsRadii[PointIndex] > 0)
						{
							const FVector3f ApicalDirection = [&]()
								{
									if (i < Branch.PointIndices.Num() - 1)
									{
										return (Point - BranchHierarchy.Points[Branch.PointIndices[i + 1]]).GetSafeNormal();
									}
									else if (i > 0)
									{
										return (BranchHierarchy.Points[Branch.PointIndices[i - 1]] - Point).GetSafeNormal();
									}

									return FVector3f::UpVector;
								}();


							DrawDebugCircle(PDI, FVector(Point), FRotationMatrix::MakeFromX(FVector(ApicalDirection)).ToQuat(), BranchHierarchy.PointsRadii[PointIndex], 8, FColor::Red, SDPG_Foreground, 2);
						}
					}

					if (i != Branch.PointIndices.Num() - 1)
					{
						const int32 PointIndex2 = Branch.PointIndices[i + 1];
						const FVector3f& Point2 = BranchHierarchy.Points[PointIndex2];

						PDI->DrawLine(FVector(Point), FVector(Point2), DrawColor, SDPG_Foreground, 1.f);
					}
				}

				for (int32 ChildIndex : Branch.ChildBranchIndices)
				{
					DrawBranchesRecursive(PDI, BranchHierarchy, ChildIndex, Depth + 1);
				}
			};
			
			for (const FPVBranchHierarchyDescription& BranchHierarchy : PlantDescription.BranchHierarchies)
			{
				if (BranchHierarchy.ValidateHierarchy() != FPVBranchHierarchyDescription::EValidateHierarchyResult::Success)
				{
					return;
				}

				DrawBranchesRecursive(PDI, BranchHierarchy, BranchHierarchy.RootBranchIndex, 0);
			}
		}
		
		void DrawFoliage(FPrimitiveDrawInterface* PDI) const
		{
			for (const FPVFoliagePointsDescription& FoliagePointsDescription : PlantDescription.Foliage.FoliagePoints)
			{
				for (int32 i = 0; i < FoliagePointsDescription.Positions.Num(); ++i)
				{
					const FVector3f Position = FoliagePointsDescription.Positions[i];
					const FQuat4f Orientation = FoliagePointsDescription.Orientations[i];
					const FVector3f Scale = FoliagePointsDescription.Scales[i];
					const FMeshDescription& MeshDescription = FoliageMeshDescriptions[FoliagePointsDescription.FoliageIndices[i]];
					
					for (FTriangleID TriangleID : MeshDescription.Triangles().GetElementIDs())
					{
						const TConstArrayView<FVertexInstanceID> VertexInstances = MeshDescription.GetTriangleVertexInstances(TriangleID);

						const FVertexID VertexID0 = MeshDescription.GetVertexInstanceVertex(VertexInstances[0]);
						const FVertexID VertexID1 = MeshDescription.GetVertexInstanceVertex(VertexInstances[1]);
						const FVertexID VertexID2 = MeshDescription.GetVertexInstanceVertex(VertexInstances[2]);

						FVector3f Vertex0Position = MeshDescription.GetVertexPosition(VertexID0);
						FVector3f Vertex1Position = MeshDescription.GetVertexPosition(VertexID1);
						FVector3f Vertex2Position = MeshDescription.GetVertexPosition(VertexID2);

						Vertex0Position *= Scale;
						Vertex0Position = Orientation.RotateVector(Vertex0Position);
						Vertex0Position += Position;

						Vertex1Position *= Scale;
						Vertex1Position = Orientation.RotateVector(Vertex1Position);
						Vertex1Position += Position;

						Vertex2Position *= Scale;
						Vertex2Position = Orientation.RotateVector(Vertex2Position);
						Vertex2Position += Position;

						PDI->DrawLine(FVector(Vertex0Position), FVector(Vertex1Position), FLinearColor(FColor::Orange), SDPG_Foreground, 1);
						PDI->DrawLine(FVector(Vertex1Position), FVector(Vertex2Position), FLinearColor(FColor::Orange), SDPG_Foreground, 1);
						PDI->DrawLine(FVector(Vertex2Position), FVector(Vertex0Position), FLinearColor(FColor::Orange), SDPG_Foreground, 1);
					}
				}
			}
		}

		virtual void GetDynamicMeshElements(
			const TArray<const FSceneView*>& Views,
			const FSceneViewFamily& ViewFamily,
			uint32 VisibilityMap,
			FMeshElementCollector& Collector
		) const override
		{
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
			{
				if (VisibilityMap & (1 << ViewIndex))
				{
					const FSceneView* View = Views[ViewIndex];

#if UE_ENABLE_DEBUG_DRAWING
					FPrimitiveDrawInterface* PDI = Collector.GetDebugPDI(ViewIndex);
#else	
					FPrimitiveDrawInterface* PDI = Collector.GetPDI(ViewIndex);
#endif

					DrawBranchHierarchy(PDI);
					DrawFoliage(PDI);
				}
			}
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		virtual uint32 GetMemoryFootprint(void) const override
		{
			return sizeof * this + GetAllocatedSize();
		}

		virtual bool CanBeOccluded() const override { return false; }
	};

	FPVPlantDescriptionSceneProxy* Proxy = new FPVPlantDescriptionSceneProxy(this);
	return Proxy;
}

FBoxSphereBounds UPVPlantDescriptionVisualizationComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBox BBox = FBox(ForceInit);

	if (IsValid(PlantDescriptionDataAsset))
	{
		for (const FPVBranchHierarchyDescription& BranchHierarchy : PlantDescriptionDataAsset->PlantDescription.BranchHierarchies)
		{
			for (const FVector3f& Point : BranchHierarchy.Points)
			{
				BBox += FVector(Point);
			}
		}
	}

	return FBoxSphereBounds(BBox).TransformBy(LocalToWorld);
}
