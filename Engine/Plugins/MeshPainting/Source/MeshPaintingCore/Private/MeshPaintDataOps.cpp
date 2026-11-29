// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintDataOps.h"

#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "IMeshPaintComponentAdapter.h"
#include "Math/GenericOctree.h"
#include "MeshPaintSkeletalMeshPropagation.h"
#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshResources.h"
#include "VT/MeshPaintVirtualTexture.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::MeshPaintingCore
{
	namespace Private
	{
		void ApplyVertexColorsToAllStaticMeshLODs(UStaticMeshComponent* StaticMeshComponent)
		{
			// If a static mesh component was found, apply LOD0 painting to all lower LODs.
			if (!StaticMeshComponent || !StaticMeshComponent->GetStaticMesh())
			{
				return;
			}

			if (StaticMeshComponent->LODData.Num() < 1)
			{
				//We need at least some painting on the base LOD to apply it to the lower LODs
				return;
			}

			//Make sure we have something paint in the LOD 0 to apply it to all lower LODs.
			if (StaticMeshComponent->LODData[0].OverrideVertexColors == nullptr && StaticMeshComponent->LODData[0].PaintedVertices.Num() <= 0)
			{
				return;
			}

			StaticMeshComponent->bCustomOverrideVertexColorPerLOD = false;

			uint32 NumLODs = StaticMeshComponent->GetStaticMesh()->GetRenderData()->LODResources.Num();
			StaticMeshComponent->Modify();

			// Ensure LODData has enough entries in it, free not required.
			StaticMeshComponent->SetLODDataCount(NumLODs, StaticMeshComponent->LODData.Num());
			for (uint32 i = 1; i < NumLODs; ++i)
			{
				FStaticMeshComponentLODInfo* CurrInstanceMeshLODInfo = &StaticMeshComponent->LODData[i];
				FStaticMeshLODResources& CurrRenderData = StaticMeshComponent->GetStaticMesh()->GetRenderData()->LODResources[i];
				// Destroy the instance vertex  color array if it doesn't fit
				if (CurrInstanceMeshLODInfo->OverrideVertexColors
					&& CurrInstanceMeshLODInfo->OverrideVertexColors->GetNumVertices() != CurrRenderData.GetNumVertices())
				{
					CurrInstanceMeshLODInfo->ReleaseOverrideVertexColorsAndBlock();
				}

				if (CurrInstanceMeshLODInfo->OverrideVertexColors)
				{
					CurrInstanceMeshLODInfo->BeginReleaseOverrideVertexColors();
				}
				else
				{
					// Setup the instance vertex color array if we don't have one yet
					CurrInstanceMeshLODInfo->OverrideVertexColors = new FColorVertexBuffer;
				}
			}

			FlushRenderingCommands();

			const FStaticMeshComponentLODInfo& SourceCompLODInfo = StaticMeshComponent->LODData[0];
			const FStaticMeshLODResources& SourceRenderData = StaticMeshComponent->GetStaticMesh()->GetRenderData()->LODResources[0];
			for (uint32 i = 1; i < NumLODs; ++i)
			{
				FStaticMeshComponentLODInfo& CurCompLODInfo = StaticMeshComponent->LODData[i];
				FStaticMeshLODResources& CurRenderData = StaticMeshComponent->GetStaticMesh()->GetRenderData()->LODResources[i];

				check(CurCompLODInfo.OverrideVertexColors);
				check(SourceCompLODInfo.OverrideVertexColors);

				TArray<FColor> NewOverrideColors;

				RemapPaintedVertexColors(
					SourceCompLODInfo.PaintedVertices,
					SourceCompLODInfo.OverrideVertexColors,
					SourceRenderData.VertexBuffers.PositionVertexBuffer,
					SourceRenderData.VertexBuffers.StaticMeshVertexBuffer,
					CurRenderData.VertexBuffers.PositionVertexBuffer,
					&CurRenderData.VertexBuffers.StaticMeshVertexBuffer,
					NewOverrideColors
				);

				if (NewOverrideColors.Num())
				{
					CurCompLODInfo.OverrideVertexColors->InitFromColorArray(NewOverrideColors);
				}

				// Initialize the vert. colors
				BeginInitResource(CurCompLODInfo.OverrideVertexColors);
			}
		}

		struct FPaintedMeshVertex
		{
			FVector Position;
			FPackedNormal Normal;
			FColor Color;
		};

		/** Helper struct for the mesh component vert position octree */
		struct FVertexColorPropogationOctreeSemantics
		{
			enum { MaxElementsPerLeaf = 16 };
			enum { MinInclusiveElementsPerNode = 7 };
			enum { MaxNodeDepth = 12 };

			typedef TInlineAllocator<MaxElementsPerLeaf> ElementAllocator;

			/**
			 * Get the bounding box of the provided octree element. In this case, the box
			 * is merely the point specified by the element.
			 *
			 * @param	Element	Octree element to get the bounding box for
			 *
			 * @return	Bounding box of the provided octree element
			 */
			FORCEINLINE static FBoxCenterAndExtent GetBoundingBox( const FPaintedMeshVertex& Element )
			{
				return FBoxCenterAndExtent( Element.Position, FVector::ZeroVector );
			}

			/**
			 * Determine if two octree elements are equal
			 *
			 * @param	A	First octree element to check
			 * @param	B	Second octree element to check
			 *
			 * @return	true if both octree elements are equal, false if they are not
			 */
			FORCEINLINE static bool AreElementsEqual( const FPaintedMeshVertex& A, const FPaintedMeshVertex& B )
			{
				return ( A.Position == B.Position && A.Normal == B.Normal && A.Color == B.Color );
			}

			/** Ignored for this implementation */
			FORCEINLINE static void SetElementId( const FPaintedMeshVertex& Element, FOctreeElementId2 Id )
			{
			}
		};
		typedef TOctree2<FPaintedMeshVertex, FVertexColorPropogationOctreeSemantics> TVertexColorPropogationPosOctree;

		void ApplyVertexColorsToAllSkeletalMeshLODs(IMeshPaintComponentAdapter& GeometryInfo, USkeletalMeshComponent* SkeletalMeshComponent)
		{
			checkf(SkeletalMeshComponent != nullptr, TEXT("Invalid Skeletal Mesh Component"));
			USkeletalMesh* Mesh = SkeletalMeshComponent->GetSkeletalMeshAsset();
			if (Mesh)
			{
				FSkeletalMeshRenderData* Resource = Mesh->GetResourceForRendering();
				FSkeletalMeshModel* SrcMesh = Mesh->GetImportedModel();
				if (Resource)
				{
					const int32 NumLODs = Resource->LODRenderData.Num();
					if (NumLODs > 1)
					{
						const FSkeletalMeshLODRenderData& BaseLOD = Resource->LODRenderData[0];
						GeometryInfo.PreEdit();				

						PropagateVertexPaintToSkeletalMesh(Mesh, 0);

						FBox BaseBounds(ForceInitToZero);

						TArray<FPaintedMeshVertex> PaintedVertices;
						PaintedVertices.Empty(BaseLOD.GetNumVertices());

						FPaintedMeshVertex PaintedVertex;
						for (uint32 VertexIndex = 0; VertexIndex < BaseLOD.GetNumVertices(); ++VertexIndex )
						{
							const FVector VertexPos = (FVector)BaseLOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(VertexIndex);

							FPackedNormal VertexTangentX, VertexTangentZ;
							VertexTangentX = BaseLOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentX(VertexIndex);
							VertexTangentZ = BaseLOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(VertexIndex);

							BaseBounds += VertexPos;
							PaintedVertex.Position = VertexPos;
							PaintedVertex.Normal = VertexTangentZ;
							PaintedVertex.Color = BaseLOD.StaticVertexBuffers.ColorVertexBuffer.VertexColor(VertexIndex);
							PaintedVertices.Add(PaintedVertex);
						}

						for (int32 LODIndex = 1; LODIndex < NumLODs; ++LODIndex)
						{
							// Do something
							FSkeletalMeshLODRenderData& ApplyLOD = Resource->LODRenderData[LODIndex];
							FSkeletalMeshLODModel& SrcLOD = SrcMesh->LODModels[LODIndex];

							FBox CombinedBounds = BaseBounds;
							Mesh->GetLODInfo(LODIndex)->bHasPerLODVertexColors = false;

							if (!ApplyLOD.StaticVertexBuffers.ColorVertexBuffer.IsInitialized())
							{
								ApplyLOD.StaticVertexBuffers.ColorVertexBuffer.InitFromSingleColor(FColor::White, ApplyLOD.GetNumVertices());
							}

							for (uint32 VertIndex=0; VertIndex<ApplyLOD.GetNumVertices(); VertIndex++)
							{
								const FVector VertexPos = (FVector)ApplyLOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(VertIndex);
								CombinedBounds += VertexPos;
							}

							TVertexColorPropogationPosOctree VertPosOctree(CombinedBounds.GetCenter(), CombinedBounds.GetExtent().GetMax());

							// Add each old vertex to the octree
							for (const FPaintedMeshVertex& Vertex : PaintedVertices)
							{
								VertPosOctree.AddElement(Vertex);
							}

							// Iterate over each new vertex position, attempting to find the old vertex it is closest to, applying
							// the color of the old vertex to the new position if possible.
							const float DistanceOverNormalThreshold = KINDA_SMALL_NUMBER;
							check(SrcLOD.NumVertices == ApplyLOD.GetNumVertices());
							for (uint32 VertexIndex = 0; VertexIndex < ApplyLOD.GetNumVertices(); ++VertexIndex)
							{
								TArray<FPaintedMeshVertex> PointsToConsider;
								const FVector CurPosition = (FVector)ApplyLOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(VertexIndex);

								FPackedNormal VertexTangentZ;
								VertexTangentZ = BaseLOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(VertexIndex);

								FVector CurNormal = VertexTangentZ.ToFVector();

								// Iterate through the octree attempting to find the vertices closest to the current new point
								VertPosOctree.FindNearbyElements(CurPosition, [&PointsToConsider](const FPaintedMeshVertex& Vertex)
								{
									// Add all of the elements in the current node to the list of points to consider for closest point calculations
									PointsToConsider.Add(Vertex);
								});

								// If any points to consider were found, iterate over each and find which one is the closest to the new point 
								if (PointsToConsider.Num() > 0)
								{
									int32 BestVertexIndex = 0;
									FVector BestVertexNormal = PointsToConsider[BestVertexIndex].Normal.ToFVector();

									float BestDistanceSquared = (PointsToConsider[BestVertexIndex].Position - CurPosition).SizeSquared();
									float BestNormalDot = BestVertexNormal | CurNormal;

									for (int32 ConsiderationIndex = 1; ConsiderationIndex < PointsToConsider.Num(); ++ConsiderationIndex)
									{
										FPaintedMeshVertex& CheckVertex = PointsToConsider[ConsiderationIndex];
										FVector VertexNormal = CheckVertex.Normal.ToFVector();

										const float DistSqrd = (CheckVertex.Position - CurPosition).SizeSquared();
										const float NormalDot = VertexNormal | CurNormal;
										if (DistSqrd < BestDistanceSquared - DistanceOverNormalThreshold)
										{
											BestVertexIndex = ConsiderationIndex;

											BestDistanceSquared = DistSqrd;
											BestNormalDot = NormalDot;
										}
										else if (DistSqrd < BestDistanceSquared + DistanceOverNormalThreshold && NormalDot > BestNormalDot)
										{
											BestVertexIndex = ConsiderationIndex;
											BestDistanceSquared = DistSqrd;
											BestNormalDot = NormalDot;
										}
									}

									ApplyLOD.StaticVertexBuffers.ColorVertexBuffer.VertexColor(VertexIndex) = PointsToConsider[BestVertexIndex].Color;
									// Also apply to the skeletal mesh source mesh
									int32 SectionIndex = INDEX_NONE;
									int32 SectionVertexIndex = INDEX_NONE;
									SrcLOD.GetSectionFromVertexIndex(VertexIndex, SectionIndex, SectionVertexIndex);
									SrcLOD.Sections[SectionIndex].SoftVertices[SectionVertexIndex].Color = PointsToConsider[BestVertexIndex].Color;
								}
							}
							PropagateVertexPaintToSkeletalMesh(Mesh, LODIndex);
						}

						GeometryInfo.PostEdit();
					}
				}
			}
		}
	}

	void ApplyVertexColorsToAllLODs(IMeshPaintComponentAdapter& InAdapter, UMeshComponent* InMeshComponent)
	{
		if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(InMeshComponent))
		{
			Private::ApplyVertexColorsToAllStaticMeshLODs(StaticMeshComponent);
		}
		else if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InMeshComponent))
		{
			Private::ApplyVertexColorsToAllSkeletalMeshLODs(InAdapter, SkeletalMeshComponent);
		}
	}

	bool CreateComponentMeshPaintTexture(UStaticMeshComponent* InStaticMeshComponent)
	{
		if (InStaticMeshComponent == nullptr || InStaticMeshComponent->GetMeshPaintTexture() != nullptr || !InStaticMeshComponent->CanMeshPaintTextureColors())
		{
			return false;
		}

		InStaticMeshComponent->Modify();

		const uint32 TextureSize = InStaticMeshComponent->GetMeshPaintTextureResolution();
		const uint32 TextureNumMips = FMath::FloorLog2(TextureSize) + 1;

		UMeshPaintVirtualTexture* NewTexture = NewObject<UMeshPaintVirtualTexture>(InStaticMeshComponent);
		NewTexture->GetPartial<FTextureBuildData>().Source.Init(TextureSize, TextureSize, 1, TextureNumMips, TSF_BGRA8);
		NewTexture->UpdateResource();

		InStaticMeshComponent->SetMeshPaintTexture(NewTexture);
		return true;
	}
}
