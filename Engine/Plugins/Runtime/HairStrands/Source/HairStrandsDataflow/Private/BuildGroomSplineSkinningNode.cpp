// Copyright Epic Games, Inc. All Rights Reserved.

#include "BuildGroomSplineSkinningNode.h"
#include "Algo/MaxElement.h"
#include "Algo/Count.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BuildGroomSplineSkinningNode)

namespace UE::Groom::Private
{
	struct FCatmullRomSpline
	{
		TArray<FVector> CVs;
		TArray<float> Params;
		FIntVector2 Bones;

		void ClosestParam(const FVector& Position, float& Param, float& ClosestDistance) const;
		void Init(FReferenceSkeleton& Skeleton, int32 RootIndex, int32 NumSamplesPerSegment);
	};


	void FCatmullRomSpline::Init(FReferenceSkeleton& Skeleton, int32 RootIndex, int32 NumSamplesPerSegment)
	{
		// Spline evaluation code from DrawCentripetalCatmullRomSpline (DrawDebugHelpers.cpp)
		const float Alpha = 0.5f; // Centripedal Catmull-Rom

		auto GetT = [](float T, float Alpha, const FVector& P0, const FVector& P1)
			{
				const FVector P1P0 = P1 - P0;
				const float Dot = P1P0 | P1P0;
				const float Pow = FMath::Pow(Dot, Alpha * .5f);
				return Pow + T;
			};

		TArray<int32> BoneIndices;
		BoneIndices.SetNum(0);
		BoneIndices.Add(RootIndex);
		TArray<int32> Children;
		int32 ParentIndex = RootIndex;
		while (Skeleton.GetDirectChildBones(BoneIndices.Last(), Children))
		{
			if (Children.Num() > 0)
			{
				BoneIndices.Add(Children[0]);
			}
			else
			{
				// TODO: Add support for branching splines
			}
		}

		Bones[0] = RootIndex;
		Bones[1] = BoneIndices.Last();

		TArray<FTransform> BoneTransforms;
		Skeleton.GetRawBoneAbsoluteTransforms(BoneTransforms);

		const int32 NumSegments = BoneIndices.Num() - 1;

		CVs.SetNum(NumSegments * NumSamplesPerSegment + 1);
		Params.SetNum(NumSegments * NumSamplesPerSegment + 1);

		for (int32 BoneIndex = 0; BoneIndex < NumSegments; ++BoneIndex)
		{
			const FVector P0 = BoneTransforms[BoneIndices[FMath::Max(BoneIndex - 1, 0)			]].GetTranslation();
			const FVector P1 = BoneTransforms[BoneIndices[BoneIndex								]].GetTranslation();
			const FVector P2 = BoneTransforms[BoneIndices[BoneIndex + 1							]].GetTranslation();
			const FVector P3 = BoneTransforms[BoneIndices[FMath::Min(BoneIndex + 2, NumSegments)]].GetTranslation();

			const float T0 = 0.0f;
			const float T1 = GetT(T0, Alpha, P0, P1);
			const float T2 = GetT(T1, Alpha, P1, P2);
			const float T3 = GetT(T2, Alpha, P2, P3);

			const float T1T0 = T1 - T0;
			const float T2T1 = T2 - T1;
			const float T3T2 = T3 - T2;
			const float T2T0 = T2 - T0;
			const float T3T1 = T3 - T1;

			const bool bIsNearlyZeroT1T0 = FMath::IsNearlyZero(T1T0, UE_KINDA_SMALL_NUMBER);
			const bool bIsNearlyZeroT2T1 = FMath::IsNearlyZero(T2T1, UE_KINDA_SMALL_NUMBER);
			const bool bIsNearlyZeroT3T2 = FMath::IsNearlyZero(T3T2, UE_KINDA_SMALL_NUMBER);
			const bool bIsNearlyZeroT2T0 = FMath::IsNearlyZero(T2T0, UE_KINDA_SMALL_NUMBER);
			const bool bIsNearlyZeroT3T1 = FMath::IsNearlyZero(T3T1, UE_KINDA_SMALL_NUMBER);

			for (int SampleIndex = 0; SampleIndex < NumSamplesPerSegment; ++SampleIndex)
			{
				const float ParametricDistance = float(SampleIndex) / float(NumSamplesPerSegment);

				const float T = FMath::Lerp(T1, T2, ParametricDistance);

				const FVector A1 = bIsNearlyZeroT1T0 ? P0 : (T1 - T) / T1T0 * P0 + (T - T0) / T1T0 * P1;
				const FVector A2 = bIsNearlyZeroT2T1 ? P1 : (T2 - T) / T2T1 * P1 + (T - T1) / T2T1 * P2;
				const FVector A3 = bIsNearlyZeroT3T2 ? P2 : (T3 - T) / T3T2 * P2 + (T - T2) / T3T2 * P3;
				const FVector B1 = bIsNearlyZeroT2T0 ? A1 : (T2 - T) / T2T0 * A1 + (T - T0) / T2T0 * A2;
				const FVector B2 = bIsNearlyZeroT3T1 ? A2 : (T3 - T) / T3T1 * A2 + (T - T1) / T3T1 * A3;

				CVs[BoneIndex * NumSamplesPerSegment + SampleIndex] = bIsNearlyZeroT2T1 ? B1 : (T2 - T) / T2T1 * B1 + (T - T1) / T2T1 * B2;
				Params[BoneIndex * NumSamplesPerSegment + SampleIndex] = float(BoneIndices[BoneIndex]) + ParametricDistance;
			}
		}

		CVs.Last() = BoneTransforms[BoneIndices.Last()].GetTranslation();
		Params.Last() = BoneIndices.Last();
	}

	void FCatmullRomSpline::ClosestParam(const FVector& Position, float& Param, float& ClosestDistance) const
	{
		ClosestDistance = UE_MAX_FLT;
		Param = 0;

		for (int32 SampleIndex = 0; SampleIndex < CVs.Num(); ++SampleIndex)
		{
			double Distance = FVector::DistSquared(Position, CVs[SampleIndex]);

			if (Distance < ClosestDistance)
			{
				Param = Params[SampleIndex];
				ClosestDistance = Distance;
			}
		}
	}

	void BuildSplines(const TObjectPtr<USkeletalMesh> SkeletalMesh, const TArray<FString>& RootBones, int32 SamplesPerSegment, TArray<UE::Groom::Private::FCatmullRomSpline>& Splines)
	{
		if (SkeletalMesh)
		{
			if (RootBones.Num() > 0)
			{
				for (int32 BoneIndex = 0; BoneIndex < RootBones.Num(); ++BoneIndex)
				{
					int32 RootBoneIndex = SkeletalMesh->GetRefSkeleton().FindBoneIndex(FName(*RootBones[BoneIndex]));
					if (RootBoneIndex != INDEX_NONE)
					{
						UE::Groom::Private::FCatmullRomSpline Spline;
						Spline.Init(SkeletalMesh->GetRefSkeleton(), RootBoneIndex, SamplesPerSegment);
						Splines.Add(Spline);
					}
				}
			}

			// Use skeleton root if no root bones specified or found
			if (Splines.IsEmpty())
			{
				UE::Groom::Private::FCatmullRomSpline Spline;
				Spline.Init(SkeletalMesh->GetRefSkeleton(), 0, SamplesPerSegment);
				Splines.Add(Spline);
			}
		}
	}
	
	template<typename FacadeType>
	static void BuildSplineSkinningWeights(FManagedArrayCollection& GroomCollection, int GroupIndex, const TObjectPtr<USkeletalMesh> SkeletalMesh, int LODIndex,
		const TArray<UE::Groom::Private::FCatmullRomSpline>& Splines, FCollectionAttributeKey SplineParamKey, FCollectionAttributeKey SplineBoneKey)
	{
		FacadeType GroomFacade(GroomCollection);

		if (GroomFacade.IsValid() && (GroupIndex == INDEX_NONE || GroupIndex < GroomFacade.GetNumObjects()))
		{
			// Set groom meshes
			TManagedArray<TObjectPtr<UObject>>& ObjectSkeletalMeshes =
				GroomCollection.AddAttribute<TObjectPtr<UObject>>(UE::Groom::FGroomGuidesFacade::ObjectSkeletalMeshesAttribute, FacadeType::ObjectsGroup);

			TManagedArray<int32>& ObjectMeshLODs =
				GroomCollection.AddAttribute<int32>(UE::Groom::FGroomGuidesFacade::ObjectMeshLODsAttribute, FacadeType::ObjectsGroup);

			if (GroupIndex == INDEX_NONE)
			{
				for (int32 LocalIndex = 0; LocalIndex < ObjectSkeletalMeshes.Num(); ++LocalIndex)
				{
					ObjectSkeletalMeshes[LocalIndex] = SkeletalMesh;
					ObjectMeshLODs[LocalIndex] = LODIndex;
				}
			}
			else if (ObjectSkeletalMeshes.IsValidIndex(GroupIndex) && ObjectMeshLODs.IsValidIndex(GroupIndex))
			{
				ObjectSkeletalMeshes[GroupIndex] = SkeletalMesh;
				ObjectMeshLODs[GroupIndex] = LODIndex;
			}

			// Compute skinning weights
			TManagedArray<float>& VerticesSplineParams = GroomCollection.AddAttribute<float>(FName(SplineParamKey.Attribute), FName(SplineParamKey.Group));
			TManagedArray<FIntVector2>& VerticesSplineBones = GroomCollection.AddAttribute<FIntVector2>(FName(SplineBoneKey.Attribute), FName(SplineBoneKey.Group));
			TManagedArray<float>& VerticesSplineSegments = GroomCollection.AddAttribute<float>(FName("SplineSegment_Build"), FName(SplineParamKey.Group));
			TManagedArray<float>& VerticesSplineSegmentParams = GroomCollection.AddAttribute<float>(FName("SplineSegmentParam_Build"), FName(SplineParamKey.Group));

			const TArray<FVector3f>& Positions = GroomFacade.GetPointRestPositions();
			const TArray<int32>& CurvePointOffsets = GroomFacade.GetCurvePointOffsets();

			const int FirstCurveIndex = GroupIndex > 0 ? GroomFacade.GetObjectCurveOffsets()[GroupIndex - 1] : 0;
			const int LastCurveIndex = GroupIndex != INDEX_NONE ? GroomFacade.GetObjectCurveOffsets()[GroupIndex] : GroomFacade.GetNumCurves();
			const int32 NumCurves = LastCurveIndex - FirstCurveIndex;

			ParallelFor(NumCurves, [&FirstCurveIndex, &Positions, &CurvePointOffsets, &Splines, &VerticesSplineParams, &VerticesSplineBones, &VerticesSplineSegments, &VerticesSplineSegmentParams](int32 CurveIndex)
			{
				TArray<int32> SplineCounts;
				SplineCounts.Init(0, Splines.Num());
					
				const int32 FirstPoint = FirstCurveIndex + CurveIndex > 0 ? CurvePointOffsets[FirstCurveIndex + CurveIndex - 1] : 0;
				const int32 LastPoint = CurvePointOffsets[FirstCurveIndex + CurveIndex];

				for (int32 PointIndex = FirstPoint; PointIndex < LastPoint; ++PointIndex)
				{
					const FVector Position(Positions[PointIndex]);
					int32 ClosestSplineIndex = 0;
					float MinParam=0, MinDistance = UE_MAX_FLT;

					for (int32 SplineIndex = 0; SplineIndex < Splines.Num(); ++SplineIndex)
					{
						float Param, Distance;
						Splines[SplineIndex].ClosestParam(Position, Param, Distance);

						if (Distance < MinDistance)
						{
							MinParam = Param;
							MinDistance = Distance;
							ClosestSplineIndex = SplineIndex;

						}
					}
					
					VerticesSplineParams[PointIndex * 2] = MinParam;
					VerticesSplineParams[PointIndex * 2 + 1] = MinParam;
					VerticesSplineBones[PointIndex * 2] = Splines[ClosestSplineIndex].Bones;
					VerticesSplineBones[PointIndex * 2 + 1] = Splines[ClosestSplineIndex].Bones;

					++SplineCounts[ClosestSplineIndex];
				}
				
				// Ensure that all CVs on a strand are bound to the same spline
				if (Algo::Count(SplineCounts, 0) < SplineCounts.Num() - 1)
				{
					// Use the most commonly bound spline
					int32 SplineIndex = Algo::MaxElement(SplineCounts) - &SplineCounts[0];

					for (int32 PointIndex = FirstPoint; PointIndex < LastPoint; ++PointIndex)
					{
						if (VerticesSplineBones[PointIndex * 2] != Splines[SplineIndex].Bones)
						{
							const FVector Position(Positions[PointIndex]);
							float MinDistance = UE_MAX_FLT;
							float Param;
							Splines[SplineIndex].ClosestParam(Position, Param, MinDistance);
							
							VerticesSplineParams[PointIndex * 2] = Param;
							VerticesSplineParams[PointIndex * 2 + 1] = Param;
							VerticesSplineBones[PointIndex * 2] = Splines[SplineIndex].Bones;
							VerticesSplineBones[PointIndex * 2 + 1] = Splines[SplineIndex].Bones;
						}
					}
				}
			});
		}
	}

	template<typename FacadeType>
	static void ConvertFromSplineToLinearWeights(FManagedArrayCollection & GroomCollection, int32 GroomGroupIndex, const FCollectionAttributeKey & SplineParamKey, const FCollectionAttributeKey& SplineBonesKey,
		const FCollectionAttributeKey & BoneIndicesKey, const FCollectionAttributeKey & BoneWeightsKey)
	{
		const TManagedArray<float>* SplineParams = GroomCollection.FindAttributeTyped<float>(FName(SplineParamKey.Attribute), FName(SplineParamKey.Group));
		const TManagedArray<FIntVector2>* SplineBones = GroomCollection.FindAttributeTyped<FIntVector2>(FName(SplineBonesKey.Attribute), FName(SplineBonesKey.Group));

		if (SplineParams && SplineBones)
		{
			FacadeType GroomFacade(GroomCollection);

			if (GroomFacade.IsValid() && (GroomGroupIndex == INDEX_NONE || GroomGroupIndex < GroomFacade.GetNumObjects()))
			{
				bool ExistingBoneIndices = !GroomCollection.HasAttribute(FName(BoneIndicesKey.Attribute), FName(BoneIndicesKey.Group));
				TManagedArray<FIntVector4>& BoneIndices = GroomCollection.AddAttribute<FIntVector4>(FName(BoneIndicesKey.Attribute), FName(BoneIndicesKey.Group));
				TManagedArray<FVector4f>& BoneWeights = GroomCollection.AddAttribute<FVector4f>(FName(BoneWeightsKey.Attribute), FName(BoneWeightsKey.Group));

				if (!ExistingBoneIndices)
				{
					for (int32 VertexIndex = 0; VertexIndex < GroomFacade.GetNumPoints() * 2; ++VertexIndex)
					{
						BoneIndices[VertexIndex] = FIntVector4(-1, -1, -1, -1);
						BoneWeights[VertexIndex] = FVector4f(0, 0, 0, 0);
					}
				}

				TArray<int32> GroupIndices;
				if (GroomGroupIndex == INDEX_NONE)
				{
					for (int32 LocalIndex = 0; LocalIndex < GroomFacade.GetNumObjects(); ++LocalIndex)
					{
						GroupIndices.Add(LocalIndex);
					}
				}
				else
				{
					GroupIndices.Add(GroomGroupIndex);
				}

				for (int32 GroupIndex : GroupIndices)
				{
					const int FirstCurveIndex = GroupIndex > 0 ? GroomFacade.GetObjectCurveOffsets()[GroupIndex - 1] : 0;
					const int LastCurveIndex = GroomFacade.GetObjectCurveOffsets()[GroupIndex];
					const int32 FirstVertex = FirstCurveIndex > 0 ? GroomFacade.GetCurvePointOffsets()[FirstCurveIndex - 1] * 2 : 0;
					const int32 LastVertex = GroomFacade.GetCurvePointOffsets()[LastCurveIndex-1] * 2;

					for (int32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
					{
						float SplineParam = (*SplineParams)[VertexIndex];

						int Segment = trunc(SplineParam);
						float SegmentParam = SplineParam - Segment;

						if (Segment < (*SplineBones)[VertexIndex][1])
						{
							BoneIndices[VertexIndex] = FIntVector4(Segment, Segment + 1, -1 , -1);
							BoneWeights[VertexIndex] = FVector4f(1.0 - SegmentParam, SegmentParam, 0, 0);
						}
						else
						{
							BoneIndices[VertexIndex] = FIntVector4(Segment, -1, -1, -1);
							BoneWeights[VertexIndex] = FVector4f(1, 0, 0, 0);
						}
					}
				}
			}
		}
	}

	template<typename FacadeType>
	static void ConvertFromLinearToSplineWeights(FManagedArrayCollection & GroomCollection, int32 GroomGroupIndex, const FCollectionAttributeKey & SplineParamKey, const FCollectionAttributeKey & SplineBonesKey)
	{
		const TManagedArray<FIntVector4>* BoneIndices = GroomCollection.FindAttributeTyped<FIntVector4>(FName(UE::Groom::FGroomGuidesFacade::PointBoneIndicesAttribute), FacadeType::VerticesGroup);
		const TManagedArray<FVector4f>* BoneWeights = GroomCollection.FindAttributeTyped<FVector4f>(FName(UE::Groom::FGroomGuidesFacade::PointBoneWeightsAttribute), FacadeType::VerticesGroup);
		
		TManagedArray<TObjectPtr<UObject>>* ObjectSkeletalMeshes =
			GroomCollection.FindAttributeTyped<TObjectPtr<UObject>>(UE::Groom::FGroomGuidesFacade::ObjectSkeletalMeshesAttribute, FacadeType::ObjectsGroup);
		TManagedArray<int32>* ObjectMeshLODs =
			GroomCollection.FindAttributeTyped<int32>(UE::Groom::FGroomGuidesFacade::ObjectMeshLODsAttribute, FacadeType::ObjectsGroup);

		if (BoneIndices && BoneWeights && ObjectSkeletalMeshes && ObjectMeshLODs && !SplineParamKey.Attribute.IsEmpty() && !SplineBonesKey.Attribute.IsEmpty())
		{
			FacadeType GroomFacade(GroomCollection);

			if (GroomFacade.IsValid() && (GroomGroupIndex == INDEX_NONE || GroomGroupIndex < GroomFacade.GetNumObjects()))
			{
				TManagedArray<float>& VertexSplineParams = GroomCollection.AddAttribute<float>(FName(SplineParamKey.Attribute), FName(SplineParamKey.Group));
				TManagedArray<FIntVector2>& VertexSplineBones = GroomCollection.AddAttribute<FIntVector2>(FName(SplineBonesKey.Attribute), FName(SplineBonesKey.Group));

				TArray<int32> GroupIndices;
				if (GroomGroupIndex == INDEX_NONE)
				{
					for (int32 LocalIndex = 0; LocalIndex < GroomFacade.GetNumObjects(); ++LocalIndex)
					{
						GroupIndices.Add(LocalIndex);
					}
				}
				else
				{
					GroupIndices.Add(GroomGroupIndex);
				}

				for (int32 GroupIndex : GroupIndices)
				{
					if (ObjectSkeletalMeshes->IsValidIndex(GroupIndex) && ObjectMeshLODs->IsValidIndex(GroupIndex))
					{
						if (TObjectPtr<USkeletalMesh> SkeletalMesh = Cast<USkeletalMesh>((*ObjectSkeletalMeshes)[GroupIndex]))
						{
							const int FirstCurveIndex = GroupIndex > 0 ? GroomFacade.GetObjectCurveOffsets()[GroupIndex - 1] : 0;
							const int LastCurveIndex = GroomFacade.GetObjectCurveOffsets()[GroupIndex];
							const int32 FirstVertex = FirstCurveIndex > 0 ? GroomFacade.GetCurvePointOffsets()[FirstCurveIndex - 1] * 2 : 0;
							const int32 LastVertex = GroomFacade.GetCurvePointOffsets()[LastCurveIndex-1]*2;

							// Find all used bones for this group						
							TSet<int32> UsedBoneIndices;
							for (int32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
							{
								for (int32 InfluenceIndex = 0; InfluenceIndex < 4; ++InfluenceIndex)
								{
									FIntVector4 DebugInfluences = (*BoneIndices)[VertexIndex];
									if ((*BoneIndices)[VertexIndex][InfluenceIndex] != INDEX_NONE)
									{
										UsedBoneIndices.Add((*BoneIndices)[VertexIndex][InfluenceIndex]);
									}
								}
							}
							
							// Find root bones
							TArray<int32> RootBones;
							TMap<int32, int32> BoneSplineMap;
							
							const FReferenceSkeleton& Skeleton = SkeletalMesh->GetRefSkeleton();
							for (int32 BoneIndex : UsedBoneIndices)
							{
								int32 ParentIndex = Skeleton.GetParentIndex(BoneIndex);
								if (ParentIndex == INDEX_NONE || !UsedBoneIndices.Contains(ParentIndex))
								{
									RootBones.Add(BoneIndex);
								}
							}
							
							// Find end bones
							TArray<int32> EndBones;						
							TArray<int32> Children;

							for (int32 SplineIndex = 0; SplineIndex < RootBones.Num(); ++SplineIndex)
							{
								BoneSplineMap.Add(RootBones[SplineIndex], SplineIndex);
								int32 BoneIndex = RootBones[SplineIndex];

								while (Skeleton.GetDirectChildBones(BoneIndex, Children))
								{
									BoneSplineMap.Add(Children[0], SplineIndex);
									BoneIndex = Children[0];
									if (Children.Num() > 1)
									{
										// TODO: Add support for branching splines
									}
								}

								EndBones.Add(BoneIndex);
							}
							
							
							for (int32 VertexIndex = FirstVertex; VertexIndex < LastVertex; ++VertexIndex)
							{
								const FIntVector4& Influences = (*BoneIndices)[VertexIndex];
								const FVector4f& Weights = (*BoneWeights)[VertexIndex];

								int32 MaxWeightIndex = INDEX_NONE;
								float MaxWeight = 0;
								for (int32 BoneIndex = 0; BoneIndex < 4; ++BoneIndex)
								{
									if (Weights[BoneIndex] > MaxWeight)
									{
										MaxWeight = Weights[BoneIndex];
										MaxWeightIndex = BoneIndex;
									}
								}
								
								if (MaxWeight > 0)
								{
									float ParentWeight = 0, ChildWeight = 0;
									
									for (int32 InfluenceIndex = 0; InfluenceIndex < 4; ++InfluenceIndex)
									{
										if (Influences[MaxWeightIndex] > VertexSplineBones[VertexIndex][0] && Influences[InfluenceIndex] == Influences[MaxWeightIndex]-1)
										{
											ParentWeight = Weights[InfluenceIndex];
										}

										if (Influences[MaxWeightIndex] < VertexSplineBones[VertexIndex][1] && Influences[InfluenceIndex] == Influences[MaxWeightIndex] + 1)
										{
											ChildWeight = Weights[InfluenceIndex];
										}
									}
									
									if (ParentWeight > ChildWeight)
									{
										int Segment = Influences[MaxWeightIndex] - 1; 
										float SegmentParam = MaxWeight / (MaxWeight + ParentWeight);
										VertexSplineParams[VertexIndex] = Segment + SegmentParam;
									}
									else
									{
										int Segment = Influences[MaxWeightIndex];
										float SegmentParam = (1 - MaxWeight) / (MaxWeight + ChildWeight);
										VertexSplineParams[VertexIndex] = Segment + SegmentParam;
									}		
									
									const int32 SplineIndex = BoneSplineMap[Influences[MaxWeightIndex]];
									VertexSplineBones[VertexIndex] = FIntVector2(RootBones[SplineIndex], EndBones[SplineIndex]);
								}
								else if (!RootBones.IsEmpty())
								{
									// Rigidly attach to first spline root if there are no weights for this vertex
									VertexSplineBones[VertexIndex] = FIntVector2(RootBones[0], EndBones[0]);
									VertexSplineParams[VertexIndex] = 0;
								}
							}
						}
					}
				}
			}
		}
	}
}	


FBuildGroomSplineSkinWeightsNode::FBuildGroomSplineSkinWeightsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&SkeletalMesh);

	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&SplineParamKey);
	RegisterOutputConnection(&SplineBoneKey);
}

void FBuildGroomSplineSkinWeightsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		FManagedArrayCollection GroomCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		FCollectionAttributeKey ParamKey = GetSplineParamKey();
		FCollectionAttributeKey BoneKey = GetSplineBonesKey();

		if (!ParamKey.Attribute.IsEmpty() && !BoneKey.Attribute.IsEmpty() && SkeletalMesh && SkeletalMesh->IsValidLODIndex(LODIndex))
		{
			TArray<UE::Groom::Private::FCatmullRomSpline> Splines;
			UE::Groom::Private::BuildSplines(SkeletalMesh, RootBones, SamplesPerSegment, Splines);

			if (CurvesType == EGroomCollectionType::Guides)
			{
				UE::Groom::Private::BuildSplineSkinningWeights<UE::Groom::FGroomGuidesFacade>(GroomCollection, GroupIndex, SkeletalMesh, LODIndex, Splines, ParamKey, BoneKey);
			}
			else
			{
				UE::Groom::Private::BuildSplineSkinningWeights<UE::Groom::FGroomStrandsFacade>(GroomCollection, GroupIndex, SkeletalMesh, LODIndex, Splines, ParamKey, BoneKey);
			}

		}

		SetValue(Context, MoveTemp(GroomCollection), &Collection);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&SplineParamKey))
	{
		SetValue(Context, GetSplineParamKey(), &SplineParamKey);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&SplineBoneKey))
	{
		SetValue(Context, GetSplineBonesKey(), &SplineBoneKey);
	}
}

FCollectionAttributeKey FBuildGroomSplineSkinWeightsNode::GetSplineParamKey() const
{
	FCollectionAttributeKey Key;
	Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
		UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
	Key.Attribute = SplineParamName;
	return Key;
}

FCollectionAttributeKey FBuildGroomSplineSkinWeightsNode::GetSplineBonesKey() const
{
	FCollectionAttributeKey Key;
	Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
		UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
	Key.Attribute = SplineBonesParamName;
	return Key;
}

TArray<UE::Dataflow::FRenderingParameter> FBuildGroomSplineSkinWeightsNode::GetRenderParametersImpl() const
{
	if (CurvesType == EGroomCollectionType::Guides)
	{
		return { {TEXT("GuidesRender"), FName("FGroomCollection"), {TEXT("Collection")}} };
	}
	else
	{
		return { {TEXT("StrandsRender"), FName("FGroomCollection"), {TEXT("Collection")}} };
	}
}

FConvertSplineToLinearSkinWeightsNode::FConvertSplineToLinearSkinWeightsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&SplineParamKey);
	RegisterInputConnection(&SplineBonesKey);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&BoneIndicesKey);
	RegisterOutputConnection(&BoneWeightsKey);
}

void FConvertSplineToLinearSkinWeightsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		FManagedArrayCollection GroomCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		FCollectionAttributeKey SplineParam = GetSplineParamKey(Context);
		FCollectionAttributeKey SplineBones = GetSplineBonesKey(Context);

		if (!SplineParam.Attribute.IsEmpty() && !SplineBones.Attribute.IsEmpty())
		{
			if (CurvesType == EGroomCollectionType::Guides)
			{
				UE::Groom::Private::ConvertFromSplineToLinearWeights<UE::Groom::FGroomGuidesFacade>(GroomCollection, GroupIndex, SplineParam, SplineBones, GetBoneIndicesKey(), GetBoneWeightsKey());
			}
			else
			{
				UE::Groom::Private::ConvertFromSplineToLinearWeights<UE::Groom::FGroomStrandsFacade>(GroomCollection, GroupIndex, SplineParam, SplineBones, GetBoneIndicesKey(), GetBoneWeightsKey());
			}
		}
		SetValue(Context, MoveTemp(GroomCollection), &Collection);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&BoneIndicesKey))
	{
		SetValue(Context, GetBoneIndicesKey(), &BoneIndicesKey);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&BoneWeightsKey))
	{
		SetValue(Context, GetBoneWeightsKey(), &BoneWeightsKey);
	}
}

FCollectionAttributeKey FConvertSplineToLinearSkinWeightsNode::GetBoneIndicesKey() const
{
	FCollectionAttributeKey Key;
	Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
		UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
	Key.Attribute = UE::Groom::FGroomGuidesFacade::PointBoneIndicesAttribute.ToString();
	return Key;
}

FCollectionAttributeKey FConvertSplineToLinearSkinWeightsNode::GetBoneWeightsKey() const
{
	FCollectionAttributeKey Key;
	Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
		UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
	Key.Attribute = UE::Groom::FGroomGuidesFacade::PointBoneWeightsAttribute.ToString();
	return Key;
}



FCollectionAttributeKey FConvertSplineToLinearSkinWeightsNode::GetSplineParamKey(UE::Dataflow::FContext& Context) const
{
	FCollectionAttributeKey Key = GetValue(Context, &SplineParamKey, SplineParamKey);

	// If nothing set use default value
	if (Key.Attribute.IsEmpty() && Key.Group.IsEmpty())
	{
		Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
			UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
		Key.Attribute = SplineParamName;
	}

	return Key;
}

FCollectionAttributeKey FConvertSplineToLinearSkinWeightsNode::GetSplineBonesKey(UE::Dataflow::FContext& Context) const
{
	FCollectionAttributeKey Key = GetValue(Context, &SplineBonesKey, SplineBonesKey);

	if (Key.Attribute.IsEmpty() && Key.Group.IsEmpty())
	{
		Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
			UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
		Key.Attribute = SplineBonesName;
	}

	return Key;
}

TArray<UE::Dataflow::FRenderingParameter> FConvertSplineToLinearSkinWeightsNode::GetRenderParametersImpl() const
{
	if (CurvesType == EGroomCollectionType::Guides)
	{
		return { {TEXT("GuidesRender"), FName("FGroomCollection"), {TEXT("Collection")}} };
	}
	else
	{
		return { {TEXT("StrandsRender"), FName("FGroomCollection"), {TEXT("Collection")}} };
	}
}

FConvertLinearToSplineSkinWeightsNode::FConvertLinearToSplineSkinWeightsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&SplineParamKey);
	RegisterOutputConnection(&SplineBoneKey);
}

void FConvertLinearToSplineSkinWeightsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Dataflow;

	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		FManagedArrayCollection GroomCollection = GetValue<FManagedArrayCollection>(Context, &Collection);

		if (CurvesType == EGroomCollectionType::Guides)
		{
			UE::Groom::Private::ConvertFromLinearToSplineWeights<UE::Groom::FGroomGuidesFacade>(GroomCollection, GroupIndex, GetSplineParamKey(), GetSplineBonesKey());
		}
		else
		{
			UE::Groom::Private::ConvertFromLinearToSplineWeights<UE::Groom::FGroomStrandsFacade>(GroomCollection, GroupIndex, GetSplineParamKey(), GetSplineBonesKey());
		}

		SetValue(Context, MoveTemp(GroomCollection), &Collection);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&SplineParamKey))
	{
		SetValue(Context, GetSplineParamKey(), &SplineParamKey);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&SplineBoneKey))
	{
		SetValue(Context, GetSplineBonesKey(), &SplineBoneKey);
	}

}

TArray<UE::Dataflow::FRenderingParameter> FConvertLinearToSplineSkinWeightsNode::GetRenderParametersImpl() const
{
	if (CurvesType == EGroomCollectionType::Guides)
	{
		return { {TEXT("GuidesRender"), FName("FGroomCollection"), {TEXT("Collection")}} };
	}
	else
	{
		return { {TEXT("StrandsRender"), FName("FGroomCollection"), {TEXT("Collection")}} };
	}
}

FCollectionAttributeKey FConvertLinearToSplineSkinWeightsNode::GetSplineParamKey() const
{
	FCollectionAttributeKey Key;
	Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
		UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
	Key.Attribute = SplineParamName;
	return Key;
}

FCollectionAttributeKey FConvertLinearToSplineSkinWeightsNode::GetSplineBonesKey() const
{
	FCollectionAttributeKey Key;
	Key.Group = (CurvesType == EGroomCollectionType::Guides) ? UE::Groom::FGroomGuidesFacade::VerticesGroup.ToString() :
		UE::Groom::FGroomStrandsFacade::VerticesGroup.ToString();
	Key.Attribute = SplineBonesName;
	return Key;
}

