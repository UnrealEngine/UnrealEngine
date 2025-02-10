// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ImportSimulationCacheNode.h"
#include "ChaosClothAsset/ClothDataflowTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Chaos/CacheCollection.h"
#include "Chaos/ChaosCache.h"
#include "Dataflow/DataflowInputOutput.h"
#include "TriangleTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ImportSimulationCacheNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetImportSimulationCacheNode"

namespace UE::Chaos::ClothAsset::Private
{
	static void UpdateSimulationPositions(const FCacheEvaluationResult& EvaluatedResult, const int32 ParticleOffset, TArrayView<FVector3f> SimPositions)
	{
		const TArray<float>* const PendingPX = EvaluatedResult.Channels.Find(FName(TEXT("PositionX")));
		const TArray<float>* const PendingPY = EvaluatedResult.Channels.Find(FName(TEXT("PositionY")));
		const TArray<float>* const PendingPZ = EvaluatedResult.Channels.Find(TEXT("PositionZ"));
		check(PendingPX && PendingPY && PendingPZ);
		const int32 NumCachedParticles = EvaluatedResult.ParticleIndices.Num();
		for (int32 CachedIndex = 0; CachedIndex < NumCachedParticles; ++CachedIndex)
		{
			const int32 ParticleIndex = EvaluatedResult.ParticleIndices[CachedIndex] - ParticleOffset;
			if (SimPositions.IsValidIndex(ParticleIndex))
			{
				SimPositions[ParticleIndex].X = (*PendingPX)[CachedIndex];
				SimPositions[ParticleIndex].Y = (*PendingPY)[CachedIndex];
				SimPositions[ParticleIndex].Z = (*PendingPZ)[CachedIndex];
			}
		}
	}

	static void RecalculateSimulationNormals(TConstArrayView<FVector3f> SimPositions, const FCollectionClothConstFacade& ClothFacade, TArrayView<FVector3f> Normals)
	{
		for (FVector3f& Normal : Normals)
		{
			Normal = FVector3f::ZeroVector;
		}

		for (const FIntVector& Element : ClothFacade.GetSimIndices3D())
		{
			UE::Geometry::FTriangle3f Triangle;
			Triangle.V[0] = SimPositions[Element[0]];
			Triangle.V[1] = SimPositions[Element[1]];
			Triangle.V[2] = SimPositions[Element[2]];
			const FVector3f& Normal = Triangle.Normal();
			Normals[Element[0]] += Normal;
			Normals[Element[1]] += Normal;
			Normals[Element[2]] += Normal;
		}

		for (FVector3f& Normal : Normals)
		{
			Normal = Normal.GetSafeNormal(UE_SMALL_NUMBER, FVector3f::XAxisVector);
		}
	}

	// This follows GpuSkinVertexFactor.ush
	static void ApplyRenderDeformer(FCollectionClothFacade& ClothFacade, const TConstArrayView<FVector3f>& SimPositions, const TConstArrayView<FVector3f>& SimNormals)
	{
		for (int32 SectionIndex = 0; SectionIndex < ClothFacade.GetNumRenderPatterns(); ++SectionIndex)
		{
			FCollectionClothRenderPatternFacade RenderPatternFacade = ClothFacade.GetRenderPattern(SectionIndex);
			const int32 RenderDeformerNumInfluences = RenderPatternFacade.GetRenderDeformerNumInfluences();
			if (RenderDeformerNumInfluences > 0)
			{
				TArrayView<FVector3f> RenderPositions = RenderPatternFacade.GetRenderPosition();
				TArrayView<FVector3f> RenderNormal = RenderPatternFacade.GetRenderNormal();
				TArrayView<FVector3f> RenderTangentU = RenderPatternFacade.GetRenderTangentU();
				TArrayView<FVector3f> RenderTangentV = RenderPatternFacade.GetRenderTangentV();

				TConstArrayView<TArray<FVector4f>> PositionBaryCoordsAndDist = RenderPatternFacade.GetRenderDeformerPositionBaryCoordsAndDist();
				TConstArrayView<TArray<FVector4f>> NormalBaryCoordsAndDist = RenderPatternFacade.GetRenderDeformerNormalBaryCoordsAndDist();
				TConstArrayView<TArray<FVector4f>> TangentBaryCoordsAndDist = RenderPatternFacade.GetRenderDeformerTangentBaryCoordsAndDist();
				TConstArrayView<TArray<FIntVector3>> SimIndices3D = RenderPatternFacade.GetRenderDeformerSimIndices3D();
				TConstArrayView<TArray<float>> DeformerWeight = RenderPatternFacade.GetRenderDeformerWeight();
				TConstArrayView<float> SkinningBlend = RenderPatternFacade.GetRenderDeformerSkinningBlend();

				for (int32 Index = 0; Index < RenderPatternFacade.GetNumRenderVertices(); ++Index)
				{
					if (SkinningBlend[Index] < 1)
					{
						FVector3f AveragedSimPosition(0.f);
						FVector3f NormalPosition(0.f);
						FVector3f TangentPosition(0.f);

						float SumWeights = 0.f;
						float SimulWeight = 0.f;
						for (int32 Influence = 0; Influence < RenderDeformerNumInfluences; ++Influence)
						{
							const FVector3f& SimPosA = SimPositions[SimIndices3D[Index][Influence].X];
							const FVector3f& SimPosB = SimPositions[SimIndices3D[Index][Influence].Y];
							const FVector3f& SimPosC = SimPositions[SimIndices3D[Index][Influence].Z];

							const FVector3f& SimNormalA = SimNormals[SimIndices3D[Index][Influence].X];
							const FVector3f& SimNormalB = SimNormals[SimIndices3D[Index][Influence].Y];
							const FVector3f& SimNormalC = SimNormals[SimIndices3D[Index][Influence].Z];

							SimulWeight += 1.f - SkinningBlend[Index];

							float Weight = 1.f;
							if (RenderDeformerNumInfluences > 1)
							{
								Weight = DeformerWeight[Index][Influence];
								SumWeights += Weight;
							}
							else
							{
								Weight = 1.f;
								SumWeights = 1.f;
							}

							auto InterpolatePosition = [Weight, &SimPosA, &SimPosB, &SimPosC, &SimNormalA, &SimNormalB, &SimNormalC](const FVector4f& BaryCoord)->FVector3f
								{
									// Note: coordinates are calculated with inverted normals, so subtract them here.
									return Weight * (
										BaryCoord.X * (SimPosA - SimNormalA * BaryCoord.W) +
										BaryCoord.Y * (SimPosB - SimNormalB * BaryCoord.W) +
										BaryCoord.Z * (SimPosC - SimNormalC * BaryCoord.W));
								};

							const FVector4f& BaryCoordPos = PositionBaryCoordsAndDist[Index][Influence];
							AveragedSimPosition += InterpolatePosition(BaryCoordPos); 

							const FVector4f& BaryCoordNormal = NormalBaryCoordsAndDist[Index][Influence];
							NormalPosition += InterpolatePosition(BaryCoordNormal);

							const FVector4f& BaryCoordTangent = TangentBaryCoordsAndDist[Index][Influence];
							TangentPosition += InterpolatePosition(BaryCoordTangent);
						}


						FVector3f Normal(0.f);
						FVector3f TangentU(0.f);
						FVector3f TangentV(0.f);
						if (SumWeights > UE_KINDA_SMALL_NUMBER)
						{
							float InvWeight = 1.f / SumWeights;
							AveragedSimPosition *= InvWeight;
							TangentPosition *= InvWeight;
							NormalPosition *= InvWeight;

							TangentU = (TangentPosition - AveragedSimPosition).GetSafeNormal();
							Normal = (NormalPosition - AveragedSimPosition).GetSafeNormal();

							TangentV = FVector3f::CrossProduct(TangentU, Normal).GetSafeNormal();
						}
						else
						{
							SimulWeight = 0.f; // Fallback to skinned pos
						}

						if (RenderDeformerNumInfluences > 1)
						{
							SimulWeight /= RenderDeformerNumInfluences;
						}

						RenderPositions[Index] = FMath::Lerp(RenderPositions[Index], AveragedSimPosition, SimulWeight);
						RenderNormal[Index] = FMath::Lerp(RenderNormal[Index], Normal, SimulWeight).GetSafeNormal();
						RenderTangentU[Index] = FMath::Lerp(RenderTangentU[Index], TangentU, SimulWeight).GetSafeNormal();
						RenderTangentV[Index] = FMath::Lerp(RenderTangentV[Index], TangentV, SimulWeight).GetSafeNormal();
					}
				}
			}
		}
	}
}

FChaosClothAssetImportSimulationCacheNode::FChaosClothAssetImportSimulationCacheNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&ImportedCache);
	RegisterOutputConnection(&Collection, &Collection);
}

void FChaosClothAssetImportSimulationCacheNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		using namespace UE::Chaos::ClothAsset;

		// Evaluate in collection
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

		const UChaosCacheCollection* const InCacheCollection = GetValue(Context, &ImportedCache);

		// Always check for a valid cloth collection/facade to avoid processing non cloth collections
		FCollectionClothFacade ClothFacade(ClothCollection);

		if (ClothFacade.IsValid() && InCacheCollection && InCacheCollection->Caches.IsValidIndex(CacheIndex) && InCacheCollection->Caches[CacheIndex])
		{
			const UChaosCache* const InCache = InCacheCollection->Caches[CacheIndex];

			FCacheUserToken Token = InCache->BeginPlayback();

			FPlaybackTickRecord TickRecord;
			TickRecord.SetLastTime(CacheTime);
			TickRecord.SetDt(0.f);
			TickRecord.SetSpaceTransform(Transform);

			FCacheEvaluationContext CacheContext(TickRecord);
			CacheContext.bEvaluateTransform = false;
			CacheContext.bEvaluateCurves = false;
			CacheContext.bEvaluateEvents = false;
			CacheContext.bEvaluateChannels = true;
			CacheContext.bEvaluateNamedTransforms = true;
			const FCacheEvaluationResult EvaluatedResult = InCache->Evaluate(CacheContext, nullptr);

			const TArray<float>* const PendingPX = EvaluatedResult.Channels.Find(FName(TEXT("PositionX")));
			const TArray<float>* const PendingPY = EvaluatedResult.Channels.Find(FName(TEXT("PositionY")));
			const TArray<float>* const PendingPZ = EvaluatedResult.Channels.Find(TEXT("PositionZ"));

			if (PendingPX && PendingPY && PendingPZ)
			{
				if (bUpdateSimulationMesh)
				{
					TArrayView<FVector3f> SimPositions = ClothFacade.GetSimPosition3D();
					Private::UpdateSimulationPositions(EvaluatedResult, ParticleOffset, SimPositions);
					if (bRecalculateNormals)
					{
						Private::RecalculateSimulationNormals(SimPositions, ClothFacade, ClothFacade.GetSimNormal());
					}
				}

				if (bUpdateRenderMesh)
				{
					TArray<FVector3f> CachedSimPositions;
					TArray<FVector3f> CachedSimNormals;
					TArrayView<FVector3f> SimPositions;
					TArrayView<FVector3f> SimNormals;
					if (bUpdateSimulationMesh)
					{
						SimPositions = ClothFacade.GetSimPosition3D();
						if (bRecalculateNormals)
						{
							SimNormals = ClothFacade.GetSimNormal();
						}
						else
						{
							CachedSimNormals.SetNumUninitialized(ClothFacade.GetNumSimVertices3D());
							SimNormals = CachedSimNormals;
							Private::RecalculateSimulationNormals(SimPositions, ClothFacade, SimNormals);
						}
					}
					else
					{
						CachedSimPositions = ClothFacade.GetSimPosition3D();
						SimPositions = CachedSimPositions;
						Private::UpdateSimulationPositions(EvaluatedResult, ParticleOffset, SimPositions);
						CachedSimNormals.SetNumUninitialized(ClothFacade.GetNumSimVertices3D());
						SimNormals = CachedSimNormals;
						Private::RecalculateSimulationNormals(SimPositions, ClothFacade, SimNormals);
					}

					Private::ApplyRenderDeformer(ClothFacade, SimPositions, SimNormals);
				}
			}

			InCache->EndPlayback(Token);
		}

		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
