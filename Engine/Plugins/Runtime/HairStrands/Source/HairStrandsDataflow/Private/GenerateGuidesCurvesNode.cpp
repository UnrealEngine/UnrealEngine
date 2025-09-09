// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateGuidesCurvesNode.h"

#include "GroomBindingBuilder.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "GeometryCollection/Facades/CollectionCurveFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateGuidesCurvesNode)

namespace UE::Groom::Private
{
	FORCEINLINE void GenerateStrandsCurves(const GeometryCollection::Facades::FCollectionCurveGeometryFacade& CurvesFacade, const FDataflowCurveSelection& CurveSelection, const uint32 GuidesCount, TArray<uint32>& SampleIndices)
	{
		TArray<FVector3f> RootPositions;
		RootPositions.Reserve(CurvesFacade.GetNumCurves());

		TArray<bool> ValidPoints;
		ValidPoints.Reserve(CurvesFacade.GetNumCurves());

		const bool bValidSelection = CurveSelection.IsValidForCollection(CurvesFacade.GetManagedArrayCollection());;
			
		int32 PointOffset = 0;
		for (int32 CurveIndex = 0; CurveIndex < CurvesFacade.GetNumCurves(); ++CurveIndex)
		{
			RootPositions.Add(CurvesFacade.GetPointRestPositions()[PointOffset]);
			ValidPoints.Add( (!bValidSelection || (bValidSelection && CurveSelection.IsSelected(CurveIndex))));
			
			PointOffset = CurvesFacade.GetCurvePointOffsets()[CurveIndex];
		}

		GroomBinding_RBFWeighting::FPointsSampler PointsSampler(ValidPoints, RootPositions.GetData(), GuidesCount);
		SampleIndices = PointsSampler.SampleIndices;
	}

	FORCEINLINE void GenerateStrandsPoints(const GeometryCollection::Facades::FCollectionCurveGeometryFacade& StrandsFacade, const TArray<uint32>& SampleIndices,
		const bool bMergeGuides, GeometryCollection::Facades::FCollectionCurveGeometryFacade& GuidesFacade)
	{
		TArray<TArray<FVector3f>> GeometryPointPositions;
		TArray<TArray<int32>> GeometryCurvePoints;
		TArray<TArray<int32>> GeometrySourceIndices;
			
		GeometryPointPositions.SetNum(StrandsFacade.GetNumGeometry());
		GeometryCurvePoints.SetNum(StrandsFacade.GetNumGeometry());
		GeometrySourceIndices.SetNum(StrandsFacade.GetNumGeometry());
		
		if(bMergeGuides && GuidesFacade.GetNumGeometry() == StrandsFacade.GetNumGeometry())
		{
			int32 PointOffset = 0;
			int32 CurveOffset = 0;
			for (int32 GeometryIndex = 0; GeometryIndex < GuidesFacade.GetNumGeometry(); ++GeometryIndex)
			{
				for (int32 CurveIndex = CurveOffset; CurveIndex < GuidesFacade.GetGeometryCurveOffsets()[GeometryIndex]; ++CurveIndex)
				{
					for (int32 PointIndex = PointOffset; PointIndex < GuidesFacade.GetCurvePointOffsets()[CurveIndex]; ++PointIndex)
					{
						GeometryPointPositions[GeometryIndex].Add(GuidesFacade.GetPointRestPositions()[PointIndex]);
					}
					GeometryCurvePoints[GeometryIndex].Add(GuidesFacade.GetCurvePointOffsets()[CurveIndex]-PointOffset);
					GeometrySourceIndices[GeometryIndex].Add(GuidesFacade.GetCurveSourceIndices()[CurveIndex]);
					PointOffset = GuidesFacade.GetCurvePointOffsets()[CurveIndex];
				}
				CurveOffset = GuidesFacade.GetGeometryCurveOffsets()[GeometryIndex];
			}
		}
			
		for(const uint32& SampleIndex : SampleIndices)
		{
			const int32 PrevPoint = (SampleIndex == 0) ? 0 : StrandsFacade.GetCurvePointOffsets()[SampleIndex-1];
			const int32 NextPoint = StrandsFacade.GetCurvePointOffsets()[SampleIndex];

			const int32 GeometryIndex = StrandsFacade.GetCurveGeometryIndices()[SampleIndex];
			for(int32 PointIndex = PrevPoint; PointIndex < NextPoint; ++PointIndex)
			{
				GeometryPointPositions[GeometryIndex].Add(StrandsFacade.GetPointRestPositions()[PointIndex]);
			}
			GeometryCurvePoints[GeometryIndex].Add(NextPoint-PrevPoint);
			GeometrySourceIndices[GeometryIndex].Add(SampleIndex);
		}

		TArray<FVector3f> PointRestPositions;
		TArray<int32> GeometryCurveOffsets, CurvePointOffsets, CurveSourceIndices;
		TArray<FString> GeometryGroupNames;
		
		int32 CurveOffset = 0;
		int32 PointOffset = 0;
		for (int32 GeometryIndex = 0; GeometryIndex < StrandsFacade.GetNumGeometry(); ++GeometryIndex)
		{
			PointRestPositions.Append(GeometryPointPositions[GeometryIndex]);
			for (int32 CurveIndex = 0; CurveIndex < GeometryCurvePoints[GeometryIndex].Num(); ++CurveIndex)
			{
				PointOffset += GeometryCurvePoints[GeometryIndex][CurveIndex];
				CurvePointOffsets.Add(PointOffset);
				CurveSourceIndices.Add(GeometrySourceIndices[GeometryIndex][CurveIndex]);
			}
			CurveOffset += GeometryCurvePoints[GeometryIndex].Num();
			GeometryCurveOffsets.Add(CurveOffset);
				
			const FString GroupName = StrandsFacade.GetGeometryGroupNames()[GeometryIndex].Replace(TEXT("Strands"), TEXT("Guides"));
			GeometryGroupNames.Add(GroupName);
		}
		GuidesFacade.InitCurvesCollection(PointRestPositions, CurvePointOffsets, 
		GeometryCurveOffsets, GeometryGroupNames,  StrandsFacade.GetGeometryCurveThickness(), CurveSourceIndices);
	}

	
}

void FGenerateGuidesCurvesDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		SafeForwardInput(Context, &Collection, &Collection);
	}
}

FGenerateCurveGeometryDataflowNode::FGenerateCurveGeometryDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&SourceCurves);
	RegisterInputConnection(&CurveSelection);
	RegisterInputConnection(&CurveCount).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterOutputConnection(&Collection, &Collection);
}

void FGenerateCurveGeometryDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		FManagedArrayCollection TargetCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const FManagedArrayCollection& SourceCollection = GetValue<FManagedArrayCollection>(Context, &SourceCurves);
		const int32 CountValue = FMath::Max(1, GetValue<int32>(Context, &CurveCount));
		const FDataflowCurveSelection& DataflowSelection = GetValue<FDataflowCurveSelection>(Context, &CurveSelection);
		
		GeometryCollection::Facades::FCollectionCurveGeometryFacade SourceFacade(SourceCollection);
		
		if(SourceFacade.IsValid() && CountValue > 0)
		{
			TArray<uint32> SampleIndices;
			UE::Groom::Private::GenerateStrandsCurves(SourceFacade, DataflowSelection, CountValue, SampleIndices);

			GeometryCollection::Facades::FCollectionCurveGeometryFacade TargetFacade(TargetCollection);
			UE::Groom::Private::GenerateStrandsPoints(SourceFacade, SampleIndices, bMergeCurves, TargetFacade);
		}
		
		SetValue(Context, MoveTemp(TargetCollection), &Collection);
	}
}



