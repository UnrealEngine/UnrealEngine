// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrower.h"
#include <random>
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Implementations/PVSeedGenerator.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "UObject/Package.h"
#define LOCTEXT_NAMESPACE "Grower"

struct FPVPointGravityAttribute
{
	float Weight = 0;
	float Radius = 0;
	float GravityOverride = 0;
	int Generation = 0;
	int BudAge = 0;
	float LeafWeight = 0;
	float Length = 0;
	FVector Position = FVector::ZeroVector;
	FVector Direction = FVector::UpVector;
	FVector Up = FVector::UpVector;
	TArray<int> ChildPoints;
};

void FPVGrower::Grow(const FPVSeedPoint& SeedPoint, FManagedArrayCollection& Collection) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::Grow);
	TObjectPtr<UPVGrowerData> Skeleton = NewObject<UPVGrowerData>(GetTransientPackage(), UPVGrowerData::StaticClass(),FName("Skeleton"), RF_Public | RF_Transactional);
	InitializeGrowth(SeedPoint, Skeleton);
	IterateGrowthCycles(Skeleton);
	ConvertPointsToMeters(Skeleton);
	SplitBranchSourcePoints(Skeleton);
	FillCollection(Collection, Skeleton);
	//PrintPoints();
}

void FPVGrower::FillCollection(FManagedArrayCollection& Collection, UPVGrowerData* Skeleton) const
{
	PV::Facades::FPointFacade PointFacade = PV::Facades::FPointFacade(Collection);
	PV::Facades::FBranchFacade BranchFacade = PV::Facades::FBranchFacade(Collection);

	TArray<FVector3f> Points;
	TArray<float> LengthFromRoots;
	TArray<float> PointScaleGradients;
	TArray<float> HullGradients;
	TArray<float> MainTrunkGradients;
	TArray<float> GroundGradients;
	TArray<float> PointScales;
	TArray<TArray<FVector3f>> BudDirections;
	TArray<float> BranchGradients;
	TArray<TArray<float>> BudHormoneLevels;
	TArray<float> PlantGradients;
	TArray<float> LengthFromSeeds;
	TArray<int32> BudNumbers;
	TArray<TArray<float>> BudLightDetected;
	TArray<TArray<int32>> BudDevelopment;
	TArray<float> NjordPixelIndices;
	
	int PointIndex = 0;
	for (auto Point : Skeleton->Points)
	{ 
		Points.Add(FVector3f(Point->Position));//FVector3f(-Point->Position.X , Point->Position.Z, Point->Position.Y));
		LengthFromRoots.Add(Point->LengthFromRoot);
		PointScales.Add(Point->PScale);
		LengthFromSeeds.Add(Point->LengthFromRoot);
		BudNumbers.Add(Point->Bud.BudNumber);
		
		BudDirections.Add(Point->Bud.Direction.GetDataArray());
		BudHormoneLevels.Add(Point->Bud.HarmoneLevels.GetDataArray());
		BudDevelopment.Add(Point->Bud.Development.GetDataArray());
		BudLightDetected.Add(Point->Bud.LightDetected.GetDataArray());
		NjordPixelIndices.Add(PointIndex+1);
		PointIndex++;
	}

	PointFacade.AddElements(Points.Num());
	PointFacade.FillPositions(Points);
	PointFacade.FillLFR(LengthFromRoots);
	PointFacade.FillPointScaleGradients(PointScaleGradients);
	PointFacade.FillHullGradients(HullGradients);
	PointFacade.FillMainTrunkGradients(MainTrunkGradients);
	PointFacade.FillGroundGradients(GroundGradients);
	PointFacade.FillPointScales(PointScales);
	PointFacade.FillBudDirections(BudDirections);
	PointFacade.FillBranchGradients(BranchGradients);
	PointFacade.FillBudHormoneLevels(BudHormoneLevels);
	PointFacade.FillPlantGradients(PlantGradients);
	PointFacade.FillLengthFromSeeds(LengthFromSeeds);
	PointFacade.FillBudNumbers(BudNumbers);
	PointFacade.FillBudLightDetected(BudLightDetected);
	PointFacade.FillBudDevelopment(BudDevelopment);
	PointFacade.FillNjordPixelID(NjordPixelIndices);

	TArray<TArray<int32>> AllParents;
	TArray<TArray<int32>> AllChildren;
	TArray<TArray<int32>> AllPoints;
	TArray<int32> BranchNumbers;
	TArray<int32> BranchSourceBudNumbers;
	TArray<int32> BranchHierarchyNumbers;
	TArray<int32> BranchGenerationNumbers;
	TArray<int32> BranchParentNumbers;
	TArray<int32> PlantNumbers;

	for (auto Branch : Skeleton->Primitives)
	{
		TArray<int32> BranchPoints;
		for (auto Bud : Branch->BranchBuds)
		{
			BranchPoints.Add(Bud-1);
		}
		AllPoints.Add(BranchPoints);

		
		AllChildren.Add(Branch->Children);
		AllParents.Add(Branch->Parents);
		BranchNumbers.Add(Branch->BranchNumber);
		BranchSourceBudNumbers.Add(Branch->BranchSourceBudNumber);
		BranchGenerationNumbers.Add(Branch->Parents.Num());
		BranchHierarchyNumbers.Add(Branch->Parents.Num());
		BranchParentNumbers.Add(Branch->BranchParentNumber);
		PlantNumbers.Add(Branch->PlantNumber);
	}

	BranchFacade.AddElements(AllParents.Num());
	BranchFacade.FillParents(AllParents);
	BranchFacade.FillChildren(AllChildren);
	BranchFacade.FillBranchPoints(AllPoints);
	BranchFacade.FillBranchNumbers(BranchNumbers);
	BranchFacade.FillBranchSourceBudNumber(BranchSourceBudNumbers);
	BranchFacade.FillBranchHierarchyNumber(BranchHierarchyNumbers);
	//BranchFacade.FillBranchGenerationNumber(BranchGenerationNumbers);
	BranchFacade.FillBranchParentNumbers(BranchParentNumbers);
	BranchFacade.FillPlantNumbers(PlantNumbers);

	check(PointFacade.IsValid());
	check(BranchFacade.IsValid());
}

float FPVGrower::RandomValue(uint32 Seed) const
{
	std::default_random_engine RandomSeedEngine(Seed);
	std::uniform_real_distribution<float> Distribution(0, 1);
	return Distribution(RandomSeedEngine);
}

void FPVGrower::InitializeGrowth(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::InitializeGrowth);
	check(Skeleton);
	Skeleton->Points.Empty();
	Skeleton->Primitives.Empty();
	
	Skeleton->MaxBranchNumber = 1;
	Skeleton->MaxBudNumber = 1;
	
	UPVGrowerPoint* Point = std::move(InitializePointFromSeed(SeedPoint, Skeleton));
	UPVGrowerPrimitive* Primitive = std::move(InitializePrimitiveFromSeed(SeedPoint, Skeleton));
	Point->Primitive = Primitive;
	Skeleton->Primitives.Add(Primitive);
	Skeleton->Points.Add(Point);
	Skeleton->MinLengthFromRoot = SeedPoint.LengthFromRoot;

	//Calculate MinRootDist from seed points
}

void FPVGrower::IterateGrowthCycles(UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::IterateGrowthCycles);
	for (uint32 Cycle = 0; Cycle < GrowthCycles; Cycle++)
	{
		ExecuteGrowthCycle(Cycle, Skeleton);
	}
}

void FPVGrower::PrintPoints( UPVGrowerData* Skeleton) const
{
	for (auto Point : Skeleton->Points)
	{
		UE_LOG(LogTemp, Log, TEXT("Position %s"), *Point->Position.ToString());
	}
}

void FPVGrower::ConvertPointsToMeters(UPVGrowerData* Skeleton) const
{
	for (auto Point : Skeleton->Points)
	{
		Point->Position *= 100;
		Point->PScale = Point->Bud.LateralMeristem.LateralMeristem * 100;
	}
}

void FPVGrower::SplitBranchSourcePoints(UPVGrowerData* Skeleton) const
{
	for (auto Primitive : Skeleton->Primitives)
	{
		check(Primitive->BranchBuds.IsValidIndex(0));
		auto PointIndex = Primitive->BranchBuds[0];
		PointIndex--;
		if (Skeleton->Points.IsValidIndex(PointIndex))
		{
			UPVGrowerPoint* Point = Skeleton->Points[PointIndex];
			if (Point->Bud.Status.Seed != 1)
			{
				UPVGrowerPoint* SplitPoint = DuplicateObject<UPVGrowerPoint>(Point, Skeleton);
				SplitPoint->Bud = Point->Bud;
				Skeleton->Points.Add(SplitPoint);
				Primitive->BranchBuds[0] = Skeleton->Points.Num();
			}
		}
	}
}

UPVGrowerPoint* FPVGrower::InitializePointFromSeed(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton) const
{
	UPVGrowerPoint* Point = NewObject<UPVGrowerPoint>(Skeleton,UPVGrowerPoint::StaticClass(),NAME_None, RF_Transactional);
	FPVBud& Bud = Point->Bud;
	Bud.Direction =
	{
		SeedPoint.ApicalDirection,
		SeedPoint.AxillaryDirection,
		SeedPoint.ApicalDirection,
		SeedPoint.ApicalDirection,
		SeedPoint.ApicalDirection,
		SeedPoint.UpVector
	};

	Bud.LateralMeristem = {0,1,0,0,0,SeedPoint.LengthFromRoot,0};
	Bud.BudNumber = 1; // One For now
	
	Bud.Status = FPVBudStatus{1,0,0,1,1,0,0,0,0,0};
	Bud.HarmoneLevels = FPVBudHarmoneLevels{1,1, Branching.RadicalAuxin,0,0 };
	Bud.LightDetected = {0,0,0,0};
	Bud.Development = { 1,0,0,0,0,1};
	
	FPVSeedInfo SeedInfo
	{
		SeedPoint.SeedPScale,
		SeedPoint.SeedPScaleRatio,
		SeedPoint.SeedType,
		SeedPoint.SeedGeneration,
		SeedPoint.PlantNumber,
		SeedPoint.SeedBranchParentNumber,
		SeedPoint.SeedMaxBranchNumber,
		SeedPoint.SeedBranchSourceBudNumber,
		SeedPoint.SeedMaxBudNumber,
	};
	Point->SeedInfo = SeedInfo;

	//Apply Offset
	FPVPhyllotaxyParams PhyllotaxyLocal;
	GetPhyllotaxy(PhyllotaxyLocal, 1);
	FMatrix RotationMatrix = FQuat(Bud.Direction.Apical.GetSafeNormal(),FMath::DegreesToRadians(PhyllotaxyLocal.Offset)).ToMatrix();
	Bud.Direction.Axillary = RotationMatrix.TransformVector(Bud.Direction.Axillary);
	Bud.Direction.UpVector = RotationMatrix.TransformVector(Bud.Direction.UpVector);

	return Point;
}

UPVGrowerPrimitive* FPVGrower::InitializePrimitiveFromSeed(const FPVSeedPoint& SeedPoint, UPVGrowerData* Skeleton) const
{
	TArray<int32> BranchBuds;
	BranchBuds.Add(1);
	
	UPVGrowerPrimitive* Primitive = NewObject<UPVGrowerPrimitive>(Skeleton,UPVGrowerPrimitive::StaticClass(),NAME_None, RF_Transactional);
	Primitive->BranchNumber = SeedPoint.BranchNumber;
	Primitive->PlantNumber = SeedPoint.PlantNumber;
	Primitive->BranchBuds = BranchBuds;
	Primitive->BranchParentNumber = 0;
	Primitive->BranchSourceBudNumber = 1;
	Primitive->Parents = {0};

	return Primitive;
}

void FPVGrower::ExecuteGrowthCycle(uint32 Cycle, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::ExecuteGrowthCycle);
	CreateSprout(Cycle, Skeleton);
}

void FPVGrower::CreateSprout(uint32 Cycle, UPVGrowerData* Skeleton) const
{
	auto SproutCandidates = FindSproutCandidates(Skeleton);
	auto Sprouts = FindSprouts(SproutCandidates, Cycle, Skeleton);
	SetNumberOfTriggered(Sprouts, Skeleton);
	SetAxialElongation(Sprouts, Skeleton);
	
	ApicalGrowthCycle(Sprouts, Cycle , Skeleton);
	AxillaryGrowthCycle(Sprouts, Cycle, Skeleton);
	
	PostGrowth(Skeleton);
	ApplyGravity(Skeleton);

	OnGrowthCycleEnd(Skeleton);
}

TArray<UPVGrowerPoint*> FPVGrower::FindSproutCandidates(UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::FindSproutCandidates);
	TArray<UPVGrowerPoint*> SproutCandidates;
	for(auto Point : Skeleton->Points)
	{
		const FPVBudStatus& Status = Point->Bud.Status;
		Point->Bud.Development.BudAge = Point->Bud.Development.BudAge + 1;
		Point->Bud.Development.BranchAge = Point->Bud.Development.BranchAge + 1;
		/*UE_LOG(LogTemp, Log, TEXT("SproutCandidates:: Point Position %s , Dormant %i Triggered %i Inactive %i"),
			*Point->Position.ToString(), Status.Dormant, Status.Inactive, Status.Triggered);*/
		if (Status.Dormant == 1  && Status.Triggered == 0 && Status.Inactive == 0)
		{
			if (Point->VisAgeSenescen == 0)
			{
				SproutCandidates.Add(Point);
				/*UE_LOG(LogTemp, Log, TEXT("SproutCandidate Position %s"), *Point->Position.ToString());*/
			}
		}
	}

	return SproutCandidates;
}

TArray<UPVGrowerPoint*> FPVGrower::FindSprouts(TArray<UPVGrowerPoint*> SproutCandidates, uint32 Cycle, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::FindSprouts);
	TArray<UPVGrowerPoint*> Sprouts;

	auto SafeDivideLambda = [](float Numerator, float Denominator)->float
	{
		if (FMath::Abs(Denominator) < KINDA_SMALL_NUMBER)
		{
			return 0.0;
		}

		return Numerator / Denominator;
	};
	
	for(auto Point : SproutCandidates)
	{
		const float RootDistance = Point->LengthFromRoot;
		const float TrunkDistance = Point->LengthFromTrunk;

		const float TargetLength = TrunkGrowth.PlantLength;
		const float TargetBranchLength = TrunkGrowth.BranchLength;
		//LFR -> Length from root
		float RelativeLFR = FMath::Clamp(SafeDivideLambda(RootDistance, TargetLength), 0.0f, 1.0f);
		//LFT -> Length from trunk
		const float RelativeLFT = FMath::Clamp(SafeDivideLambda(TrunkDistance, TargetBranchLength), 0.0f, 1.0f);

		const float RelativePosZ = FMath::Clamp(SafeDivideLambda(Point->Position.Z, TargetLength), 0.0f, 1.0f);
		RelativeLFR = FMath::Lerp(RelativeLFR,RelativePosZ,TrunkGrowth.Corymb);
		
		FRandomStream RandomStream(Point->Bud.BudNumber + RandomSeed + 18385);
		const float CytokininRandom = RandomStream.FRand();
		const float ApicalParentPriorityMultiplier = TrunkGrowth.ApicalParentGrowth;
		const float AxillaryParentPriorityMultiplier = TrunkGrowth.AxillaryParentGrowth;
		const float ApicalChildPriorityMultiplier = TrunkGrowth.ApicalChildGrowth;
		const float AxillaryChildPriorityMultiplier = TrunkGrowth.AxillaryChildGrowth;
		
		float ApicalPriorityMultiplier = ApicalParentPriorityMultiplier;
		float AxillaryPriorityMultiplier = AxillaryParentPriorityMultiplier;
		const FRichCurve* ApicalGradientCurve = TrunkGrowth.ApicalPriorityGradient.GetRichCurveConst();
		const FRichCurve* ApicalGradientChildCurve = TrunkGrowth.ApicalPriorityChildGradient.GetRichCurveConst();
		const FRichCurve* AxillaryGradientCurve = TrunkGrowth.AxillaryPriorityGradient.GetRichCurveConst();
		const FRichCurve* AxillaryGradientChildCurve = TrunkGrowth.AxillaryPriorityChildGradient.GetRichCurveConst();

		check(ApicalGradientCurve);
		check(ApicalGradientChildCurve);
		check(AxillaryGradientCurve);
		check(AxillaryGradientChildCurve);

		const int Generation = Point->Bud.Development.Generation;
		
		float ApicalPriorityGradient = ApicalGradientCurve->Eval(RelativeLFR);//FMath::Lerp(0.0,1.0,RelativeLFR);
		float AxillaryPriorityGradient =  1 - AxillaryGradientCurve->Eval(RelativeLFR);//FMath::Lerp(0.0,1.0,RelativeLFR);
		FPVPhyllotaxyParams PhyllotaxyLocal;
		GetPhyllotaxy(PhyllotaxyLocal, Generation);
		FPVBranchingParams BranchingLocal;
		GetBranching(BranchingLocal, Generation);
		
		bool bIsSprout = false;
		
		if (Generation > 1)
		{
			ApicalPriorityMultiplier = ApicalChildPriorityMultiplier;
			AxillaryPriorityMultiplier = AxillaryChildPriorityMultiplier;

			if (!TrunkGrowth.bApicalUseChildGradient /*&& !TrunkGrowth.bApicalUseLFT*/)
			{
				ApicalPriorityGradient = ApicalGradientCurve->Eval(RelativeLFR);
			}
			
			else if (!TrunkGrowth.bApicalUseLFT)
			{
				ApicalPriorityGradient = ApicalGradientChildCurve->Eval(RelativeLFR);//1 - FMath::Lerp(0,1,RelativeLFT);
			}

			else
			{
				ApicalPriorityGradient = ApicalGradientChildCurve->Eval(RelativeLFT);
			}

			if (!TrunkGrowth.bAxillaryUseChildGradient /*&& !TrunkGrowth.bAxillaryUseLFT*/)
			{
				AxillaryPriorityGradient = 1- AxillaryGradientCurve->Eval(RelativeLFR);
			}
			
			else if (!TrunkGrowth.bAxillaryUseLFT)
			{
				AxillaryPriorityGradient = 1 - AxillaryGradientChildCurve->Eval(RelativeLFR);//1 - FMath::Lerp(0,1,RelativeLFT);
			}

			else
			{
				AxillaryPriorityGradient = 1 - AxillaryGradientChildCurve->Eval(RelativeLFT);
			}
		}

		if (Point->Bud.Status.ApicalMeristem == 1)
		{
			//FRandomStream ApicalPriorityRandomStream(Point->Bud.BudNumber + Cycle + 220);
			//float ApicalPriorityRandom = 1 - ApicalPriorityRandomStream.FRand();

			float ApicalPriorityRandom = FMath::Clamp(RandomValue(Point->Bud.BudNumber + Cycle + 1 + 122), 0.0, 1.0);
			float ApicalPriority = ApicalPriorityRandom * ApicalPriorityMultiplier;
			
			if (ApicalPriority > ApicalPriorityGradient)
			{
				bIsSprout = true;
			}

			if (Generation > 1 && !TrunkGrowth.bApicalUseChildGradient && TrunkGrowth.bApicalUseLFT)
			{
				ApicalPriorityGradient = ApicalGradientChildCurve->Eval(RelativeLFT);
				if (ApicalPriority < ApicalPriorityGradient)
				{
					bIsSprout = false;
				}
			}

			/*UE_LOG(LogTemp, Log, TEXT("ApicalPriorityRandom %f ApicalPriorityMultiplier %f ApicalPriority %f ApicalPriorityGradient %f Point %s bSprout %i BudNumber %i RelativeLFR %f"),
				ApicalPriorityRandom, ApicalPriorityMultiplier, ApicalPriority, ApicalPriorityGradient, *Point->Position.ToString(), (int)bIsSprout, Point->Bud.BudNumber, RelativeLFR);*/

			float CodominantRandom = RandomStream.FRand();
			if (bIsSprout && PhyllotaxyLocal.bAllowCodominantBranching && Point->Bud.HarmoneLevels.Cykininin > 0.99 && CodominantRandom > BranchingLocal.CytokininDominance)
			{
				Point->Bud.Status.ApicalMeristem = 0;
				Point->Bud.Status.Codominant = 1;
			}
		}
		else if (Point->Bud.Status.Axillary == 1)
		{
			//FRandomStream AxillaryRandomStream(Point->Bud.BudNumber + 1);
			//float AxillaryRandom = 1 - AxillaryRandomStream.FRand();

			float AxillaryRandom = RandomValue(Point->Bud.BudNumber + 136);

			if (TrunkGrowth.bAxillaryRetry)
			{
				//FRandomStream AxillaryRetryRandomStream(Point->Bud.BudNumber + Cycle + 1);
				//float AxillaryRetryRandom = 1 - AxillaryRandomStream.FRand();
				float AxillaryRetryRandom = RandomValue(Point->Bud.BudNumber + Cycle + 1 + 136);
				AxillaryRandom = AxillaryRetryRandom;
			}

			float AxillaryPriority = AxillaryRandom * AxillaryPriorityMultiplier;
			if (AxillaryPriority > AxillaryPriorityGradient)
			{
				bIsSprout = true;
			}

			if (Generation >= TrunkGrowth.MaxGeneration)
			{
				bIsSprout = false;
			}
			
			float AuxinPriority = 1 - BranchingLocal.ApicalDominance;
			if ( Point->Bud.HarmoneLevels.Apical > AuxinPriority  || Point->Bud.HarmoneLevels.Radical > 0.05)
			{
				bIsSprout = false;
			}

			if (Point->Bud.LightDetected.Available < BranchingLocal.LightRequirement)
			{
				bIsSprout = false;
			}

			float MinGravityDot = BranchingLocal.MinGravitationalDot;
			MinGravityDot -= 0.5;
			MinGravityDot *= 2.0;
			FVector Axillary = Point->Bud.Direction.Axillary;
			float GravityDot = Axillary.Dot(FVector{0,0,1});
			if (GravityDot < MinGravityDot)
			{
				bIsSprout = false;
			}

			/*UE_LOG(LogTemp, Log, TEXT("AxillaryRandom %f AxillaryPriorityMultiplier %f AxillaryPriority %f AxillaryPriorityGradient %f Point %s bSprout %i BudNumber %i RelativeLFR %f"),
				AxillaryRandom, AxillaryPriorityMultiplier, AxillaryPriority, AxillaryPriorityGradient, *Point->Position.ToString(), (int)bIsSprout, Point->Bud.BudNumber, RelativeLFR);
				*/

		}

		if (bIsSprout)
		{
			Sprouts.Add(Point);
			//UE_LOG(LogTemp, Log, TEXT("Sprout Position %s"), *Point->Position.ToString());
		}
	}

	return Sprouts;
}

void FPVGrower::SetNumberOfTriggered(TArray<UPVGrowerPoint*> Sprouts, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::SetNumberOfTriggered);
	for (auto Sprout : Sprouts)
	{
		FPVPhyllotaxyParams PhyllotaxyLocal;
		GetPhyllotaxy(PhyllotaxyLocal, Sprout->Bud.Development.Generation);
		
		int NumTriggered = 0;
		FRandomStream RandomStream(0);
		float Random = RandomStream.FRand();
			
		if (Sprout->Bud.Status.Codominant == 1)
		{
			FVector2f NewRange = FVector2f(PhyllotaxyLocal.CodominantBudMin, PhyllotaxyLocal.CodominantBudMax);
			float RandomBud = FMath::GetMappedRangeValueClamped( FVector2f(0.0,1.0),NewRange ,Random);//FMath::Lerp(PhyllotaxyLocal.CodominantBudMin, PhyllotaxyLocal.CodominantBudMax ,Random);
			NumTriggered = static_cast<int>(RandomBud);
			Sprout->Bud.Status.Triggered = 1;
			Sprout->Bud.Status.NumTriggered = NumTriggered;
		}
		if (Sprout->Bud.Status.Axillary == 1)
		{
			//Replace Axillary with bud min
			FVector2f NewRange = FVector2f(GetPhyllotaxyMin(PhyllotaxyLocal), GetPhyllotaxyMax(PhyllotaxyLocal));
			float RandomBud = FMath::GetMappedRangeValueClamped( FVector2f(0.0,1.0),NewRange ,Random);//FMath::Lerp(PhyllotaxyLocal.CodominantBudMin, PhyllotaxyLocal.CodominantBudMax ,Random);
			
			//float RandomBud = FMath::Lerp(GetPhyllotaxyMin(PhyllotaxyLocal), GetPhyllotaxyMax(PhyllotaxyLocal) ,Random);
			NumTriggered = static_cast<int>(RandomBud);
			Sprout->Bud.Status.Triggered = 1;
			Sprout->Bud.Status.NumTriggered = NumTriggered;
		}
	}
}

uint32 FPVGrower::GetPhyllotaxyMin(const FPVPhyllotaxyParams& InPhyllotaxy) const
{
	if (InPhyllotaxy.Type == EPVGrowthPhyllotaxyType::Whorled ) return InPhyllotaxy.Min;
	else if (InPhyllotaxy.Type == EPVGrowthPhyllotaxyType::Alternate) return 1;
	else if (InPhyllotaxy.Type == EPVGrowthPhyllotaxyType::Spiral) return 1;
	return 2;
}

uint32 FPVGrower::GetPhyllotaxyMax(const FPVPhyllotaxyParams& InPhyllotaxy) const
{
	if (InPhyllotaxy.Type == EPVGrowthPhyllotaxyType::Whorled ) return InPhyllotaxy.Max;
	else if (InPhyllotaxy.Type == EPVGrowthPhyllotaxyType::Alternate) return 1;
	else if (InPhyllotaxy.Type == EPVGrowthPhyllotaxyType::Spiral) return 1;
	return 2;
}

void FPVGrower::SetAxialElongation(TArray<UPVGrowerPoint*> Sprouts, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::SetAxialElongation);
	for (auto Sprout : Sprouts)
	{
		int Generation = Sprout->Bud.Development.Generation;
		uint32 NumTriggered = Sprout->Bud.Status.NumTriggered;
		FPVAxialParams AxialElongationLocal = AxialParams;

		float Elongation = AxialElongationLocal.Elongation;

		if (Generation > 1)
		{
			Elongation = AxialElongationLocal.Elongation * AxialElongationLocal.ChildScale;
		}

		if (Sprout->Bud.Status.ApicalMeristem == 1)
		{
			NumTriggered = 1;
		}

		float LightAdjustedElongation = 0;
		if (AxialElongationLocal.LightEffect > 0)
		{
			LightAdjustedElongation = Elongation + (Elongation * (1 - Sprout->Bud.LightDetected.Available));
		}
		else
		{
			LightAdjustedElongation = Elongation * Sprout->Bud.LightDetected.Available;
		}

		LightAdjustedElongation = FMath::Lerp(Elongation, LightAdjustedElongation, FMath::Abs(AxialElongationLocal.LightEffect));

		float AxillaryAuxinInhibition = Sprout->Bud.HarmoneLevels.AxillaryInhibition;
		AxillaryAuxinInhibition = 1 - AxillaryAuxinInhibition;

		float AuxinAdjustedAxialElongation = FMath::Lerp(0, LightAdjustedElongation, AxillaryAuxinInhibition);
		AuxinAdjustedAxialElongation = FMath::Lerp(LightAdjustedElongation,AuxinAdjustedAxialElongation,AxialElongationLocal.AuxinEffect);

		float SeedPScaleRatio = FMath::Lerp(1, Sprout->SeedInfo.PScaleRatio, AxialElongationLocal.SeedScaleEffect);

		for (uint32 i=0; i < NumTriggered; i++)
		{
			float RandomSeedLocal = RandomSeed + 2997 + i;
			FRandomStream RandomStream(RandomSeedLocal);
			float Random = RandomStream.FRand();
			float RandomAxialMultiplier = FMath::Lerp((1 - AxialElongationLocal.Random) , (1 + AxialElongationLocal.Random),Random);
			float RandomAdjustedAxialElongation = AuxinAdjustedAxialElongation * RandomAxialMultiplier;

			Sprout->NextAxialElongations.Add(FMath::Lerp(RandomAdjustedAxialElongation, AxialParams.Elongation, AxialElongationLocal.GibberellicAcid) * SeedPScaleRatio);
		}
	}
}

void FPVGrower::ApicalGrowthCycle(TArray<UPVGrowerPoint*> Sprouts, uint32 Cycle, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::ApicalGrowthCycle);
	for (auto Sprout : Sprouts)
	{
		if (Sprout->Bud.Status.ApicalMeristem == 1)
		{
			int Generation = Sprout->Bud.Development.Generation;
			FPVPhototropismParams PhototropismLocal;
			GetPhototropism(PhototropismLocal, Generation);
			FPVRandomAngleParams RandomAngleLocal;
			GetRandomAngle(RandomAngleLocal, Generation);
			FPVPhyllotaxyParams PhyllotaxyLocal;
			GetPhyllotaxy(PhyllotaxyLocal, Generation);
			FPVBranchingParams BranchingLocal;
			GetBranching(BranchingLocal, Generation);
			
			//Set Axillary Direction
			float AxillaryRotationDegree = Phyllotaxy.Type == EPVGrowthPhyllotaxyType::Spiral ? FMath::DegreesToRadians((float)PhyllotaxyLocal.Formation + PhyllotaxyLocal.AdditionalAngle)  : FMath::DegreesToRadians((float)PhyllotaxyTypeAngles[(int)PhyllotaxyLocal.Type] + PhyllotaxyLocal.AdditionalAngle);
			FQuat Quaternion = FQuat(Sprout->Bud.Direction.Apical.GetSafeNormal(), AxillaryRotationDegree);
			FVector NextAxillaryDirection = Quaternion.RotateVector(Sprout->Bud.Direction.Axillary);
			
			Sprout->NextAxillaryDirection = NextAxillaryDirection;

			float ApicalPhototropism = PhototropismLocal.Apical;
			float ApicalPhototropismBias = Phototropism.ApicalBias;

			FVector BudLightOptimalDirection = Sprout->Bud.Direction.LightOptimal;
			FVector BudLightSubOptimalDirection = Sprout->Bud.Direction.LightSubOptimal;
			
			//Stagger apical
			FVector NextApicalDirection = Sprout->Bud.Direction.Apical;
			
			if (Sprout->Bud.Status.Seed != 1 && PhyllotaxyLocal.Stagger > 0.001f)
			{
				float AxilDegree = PhyllotaxyLocal.AxilAngle;
				FVector CrossVec = FVector::CrossProduct(NextApicalDirection,NextAxillaryDirection);
				//UE_LOG(LogProceduralVegetation, Log, TEXT("CrossVec : %s" ), *CrossVec.ToString());
				//CrossVec = !bInvert ? CrossVec :-CrossVec;
				float StaggerAmount = FMath::DegreesToRadians((90.0 - AxilDegree) * PhyllotaxyLocal.Stagger);
				FQuat Rotation = FQuat(CrossVec,StaggerAmount);
				NextApicalDirection = Rotation.RotateVector(NextApicalDirection);
				//UE_LOG(LogProceduralVegetation, Log, TEXT("Stagger Amount : %f , NextApicalDirection : %s , Sprout->Bud.Direction.Axillary : %s , NextAxillaryDirection : %s") , StaggerAmount, *NextApicalDirection.ToString(), *Sprout->Bud.Direction.Axillary.ToString(), *NextAxillaryDirection.ToString());
				//UE_LOG(LogProceduralVegetation, Log, TEXT("Stagger Amount : %f , NextApicalDirection : %s , Sprout->Bud.Direction.Apical : %s , NextAxillaryDirection : %s") , StaggerAmount, *NextApicalDirection.ToString(), *Sprout->Bud.Direction.Apical.ToString(), *NextAxillaryDirection.ToString());
			}

			//Apical Randomness
			float RandomApicalAngle = RandomAngleLocal.Apical;
			RandomApicalAngle = RandomApicalAngle * 0.017453;
			float RandomSeedLocal = Sprout->Bud.BudNumber + RandomSeed + 28776;
			FRandomStream RandomStream(RandomSeedLocal);
			float RandomValue = RandomStream.FRand();
			NextApicalDirection = SampleDirectionCone(NextApicalDirection, RandomApicalAngle, RandomValue, RandomValue);
			

			//Apical Phototropism
			if (Sprout->Bud.LightDetected.Collision == 1)
			{
				ApicalPhototropism = 1;
				ApicalPhototropismBias = 0;
			}

			if (Sprout->Bud.Status.Seed == 1)
			{
				ApicalPhototropism = 0;
			}
			
			FVector LightDirection = FMath::Lerp(BudLightOptimalDirection,BudLightSubOptimalDirection,ApicalPhototropismBias);
			NextApicalDirection = FMath::Lerp(NextApicalDirection,LightDirection,ApicalPhototropism);
			
			//Set Guide Direction
			/*if(foundGuide==1 && useGuide==1){
				NextApicalDirection = FVector::Normalize(FVector::SlerpNormals(NextApicalDirection,GuideDirection,GuideFollowStrength));
			}*/
    
			Sprout->NextApicalDirection = NextApicalDirection;


			//Set Next UpVector
			FQuat RotationDihedral = FQuat::FindBetweenVectors(Sprout->Bud.Direction.Apical,NextApicalDirection);
			FVector NextUpVector = RotationDihedral.RotateVector(Sprout->Bud.Direction.UpVector);
			
			Sprout->NextUpVector = NextUpVector;

			//UE_LOG(LogProceduralVegetation, Log, TEXT("NextAxillaryDirection Before : %s" ), *NextAxillaryDirection.ToString());
			NextAxillaryDirection = RotationDihedral.RotateVector(NextAxillaryDirection);
			//UE_LOG(LogProceduralVegetation, Log, TEXT("NextAxillaryDirection After : %s" ), *NextAxillaryDirection.ToString());
			
			Sprout->NextAxillaryDirection = NextAxillaryDirection;

			//Create New Sprout

			float CytokininBuildup = BranchingLocal.CytokininBuildup;
			float CytokininRandom = BranchingLocal.CytokininRandomness;
    
			// Calculate Cytokinin
			FRandomStream CytokininRandomStream(Sprout->Bud.BudNumber + 277);
			float CytokininRandomValue = CytokininRandomStream.FRand() * CytokininBuildup;
			float NewCytokininValue = Sprout->Bud.HarmoneLevels.Cykininin + FMath::Lerp(CytokininBuildup,CytokininRandomValue,CytokininRandom);
			NewCytokininValue = FMath::Clamp(NewCytokininValue,0,1);
			
			// Create New Shoot
			FVector OldPos = Sprout->Position;
			FVector NewPos = OldPos + (NextApicalDirection * Sprout->NextAxialElongations[0]);

			UPVGrowerPoint* NewPoint = NewObject<UPVGrowerPoint>(Skeleton, UPVGrowerPoint::StaticClass(), NAME_None, RF_Transactional);
			//int NewMeristem = addpoint(0,newPos);
			//int SourceInternodePrim = pointprims(0,@ptnum)[0];
			//addvertex(0,sourceInternodePrim,newMeristem);
			NewPoint->bNewBud = true;
			NewPoint->Position = NewPos;
			// Set New Shoot Attributes
			NewPoint->Bud.Status = FPVBudStatus{1,0,0,0,1,0,0,0,0,0};
			NewPoint->Bud.HarmoneLevels = FPVBudHarmoneLevels{1,1,Sprout->Bud.HarmoneLevels.AxillaryInhibition,Sprout->Bud.HarmoneLevels.Radical/2,0,NewCytokininValue};
			NewPoint->Bud.Development = FPVBudDevelopment{Sprout->Bud.Development.Generation,0,Sprout->Bud.Development.BranchAge,0,0,0};
			NewPoint->Bud.Direction = FPVBudDirection{NextApicalDirection, NextAxillaryDirection, NextApicalDirection, NextApicalDirection, NextApicalDirection, NextUpVector};
			NewPoint->Bud.LateralMeristem = FPVBudLateralMeristem(0,Sprout->Bud.LateralMeristem.Multiplier,0,0,0,(Sprout->LengthFromRoot + Sprout->NextAxialElongations[0]),0);
			NewPoint->SeedInfo = Sprout->SeedInfo;
			NewPoint->LengthFromRoot = NewPoint->Bud.LateralMeristem.RootDistance;
			if(Sprout->Bud.Development.Generation > 1)
			{
				NewPoint->LengthFromTrunk = FMath::Abs(NewPoint->LengthFromRoot - Sprout->NextAxialElongations[0]);
			}
			// Set Old Shoot Attributes
			Sprout->Bud.Status.ApicalMeristem = 0;
			Sprout->Bud.Status.Axillary = 1;
			Sprout->Neighbors.Add(NewPoint);
			NewPoint->Neighbors.Add(Sprout);
			//i@sprout = 0;
			NewPoint->Primitive = Sprout->Primitive;
			Skeleton->Points.Add(NewPoint);

			//UE_LOG(LogTemp, Log, TEXT("NewPoint Position %s"), *NewPoint->Position.ToString());
		}
	}
}

FVector FPVGrower::SampleDirectionCone(const FVector &Direction, float AngleInRadians, float RandomX, float RandomY) const
{
	FVector NormalizeDirection = Direction.GetSafeNormal();

	float CosAngle = FMath::Cos(AngleInRadians);
	float Z = FMath::Lerp(1.0, CosAngle, RandomX);

	float Phi = RandomY * 2.0f * PI;
	float SinAngle = FMath::Sqrt(1.0f - Z  * Z);

	FVector Dir(SinAngle * FMath::Cos(Phi), SinAngle * FMath::Sin(Phi), Z);
	//Dir = FVector(-Dir.X, Dir.Z, Dir)

	FVector Up = NormalizeDirection;
	FVector Right = NormalizeDirection.RotateAngleAxis(90,FVector::ForwardVector);//FVector::CrossProduct(FVector::RightVector, Up);
	FVector Forward = FVector::CrossProduct(Up, Right);

	FVector Result = Dir.X * Forward + Dir.Y * Right + Dir.Z * Up;
	return Result.GetSafeNormal();
}

void FPVGrower::AxillaryGrowthCycle(TArray<UPVGrowerPoint*> Sprouts, uint32 Cycle, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::AxillaryGrowthCycle);
	for (auto Sprout : Sprouts)
	{
		if (Sprout->Bud.Status.Axillary == 1)
		{
			int Generation = Sprout->Bud.Development.Generation;
			FPVPhototropismParams PhototropismLocal;
			GetPhototropism(PhototropismLocal, Generation);
			FPVRandomAngleParams RandomAngleLocal;
			GetRandomAngle(RandomAngleLocal, Generation);
			FPVPhyllotaxyParams PhyllotaxyLocal;
			GetPhyllotaxy(PhyllotaxyLocal, Generation);
			FPVBranchingParams BranchingLocal;
			GetBranching(BranchingLocal, Generation);
			
			bool bReset = PhyllotaxyLocal.bReset;
			float Offset = PhyllotaxyLocal.Offset;
			
			if (Generation > 1)
			{
				bReset = false;
				//Offset = 0.0;
			}

			FPVBud& Bud = Sprout->Bud;

			int32 NumTriggered = Bud.Status.NumTriggered;
			float MultiBranchDegree = NumTriggered == 0 ? 0 : 360/float(NumTriggered);

			TArray<FVector> NextApicalDirectionArray, NextAxillaryDirectionArray, NextUpVectorArray;
			FVector RotationAxis, RotatedDirection, NoAxilApicalDirection;
			float RotationDegree;
			FQuat RotationDihedral;

			// ------------------- Start Vector Modification -------------- //
			FVector PhototropicDirection = FMath::Lerp(Bud.Direction.LightOptimal, Bud.Direction.LightSubOptimal, PhototropismLocal.AxillaryBias);
			PhototropicDirection.Normalize();

			check(Sprout->Primitive);
			int32 BranchNumber = Sprout->Primitive->BranchNumber;
			TArray<int32> Parents = Sprout->Primitive->Parents;
			Parents.Add(BranchNumber);
			int32 RandomSeedLocal = RandomSeed + 2997;
			
			for (int32 i=0; i < NumTriggered; i++)
			{
				FVector BaseAxillaryDirection = FVector::CrossProduct(Bud.Direction.Apical,Bud.Direction.Axillary);
				FVector BaseApicalDirection = Bud.Direction.Apical;
				FVector BaseUpVector = BaseApicalDirection;

				// Set Base Axillary Direction
				if (!bReset)
				{
					RotationAxis = BaseApicalDirection;
					RotationDegree = FMath::DegreesToRadians(static_cast<float>(PhyllotaxyLocal.Formation)  + PhyllotaxyLocal.AdditionalAngle);
					FQuat Rotation = FQuat(RotationAxis,RotationDegree);
					RotatedDirection = Rotation.RotateVector(Bud.Direction.Axillary);
					RotationDihedral = FQuat::FindBetweenVectors(BaseApicalDirection,Bud.Direction.Axillary);
					BaseAxillaryDirection = RotationDihedral.RotateVector(RotatedDirection);
				}
        
				// Set Next Generation Up Vector
				if (Generation > 1)
				{
					RotationDihedral = FQuat::FindBetweenVectors(BaseApicalDirection,Bud.Direction.Axillary);
					BaseUpVector = RotationDihedral.RotateVector(Bud.Direction.UpVector);
				}
				// Offset Axillary Offset
				else
				{
					RotationAxis = Bud.Direction.Axillary;//BaseApicalDirection;
					RotationDegree = FMath::DegreesToRadians((Offset/*PhyllotaxyLocal.Offset*/));
					FQuat Rotation = FQuat(RotationAxis,RotationDegree);
					BaseAxillaryDirection = Rotation.RotateVector(BaseAxillaryDirection);
					BaseUpVector = Rotation.RotateVector(BaseUpVector);
				}

				// Set Axil Angle
				RotationAxis = FVector::CrossProduct(Bud.Direction.Apical,Bud.Direction.Axillary);
				RotationDegree = FMath::DegreesToRadians(static_cast<float>(-PhyllotaxyLocal.AxilAngle));
				FQuat Rotation = FQuat(RotationAxis,RotationDegree);
				BaseApicalDirection = Rotation.RotateVector(Bud.Direction.Axillary);
				BaseAxillaryDirection = Rotation.RotateVector(BaseAxillaryDirection);
				BaseUpVector = Rotation.RotateVector(BaseUpVector);
				
				// Rotate Multi Branch
				RotationAxis = Bud.Direction.Apical;
				RotationDegree = FMath::DegreesToRadians((MultiBranchDegree * i));
				Rotation = FQuat(RotationAxis,RotationDegree);
				BaseApicalDirection = Rotation.RotateVector(BaseApicalDirection);
				BaseAxillaryDirection = Rotation.RotateVector(BaseAxillaryDirection);
				BaseUpVector = Rotation.RotateVector(BaseUpVector);
				NoAxilApicalDirection = Rotation.RotateVector(Bud.Direction.Axillary);

				//Stagger
				
				if (Sprout->Bud.Status.Seed != 1 && PhyllotaxyLocal.Stagger > 0.001f)
				{
					float AxilDegree = PhyllotaxyLocal.AxilAngle;
					FVector CrossVec = FVector::CrossProduct(Bud.Direction.Apical, BaseApicalDirection);
					//CrossVec = !bInvert ? CrossVec :-CrossVec;
					float StaggerAmount = FMath::DegreesToRadians((90.0 - AxilDegree) * 0.5f * PhyllotaxyLocal.Stagger);
					Rotation = FQuat(CrossVec,StaggerAmount);
					BaseApicalDirection = Rotation.RotateVector(BaseApicalDirection);
				}
				
				// Flatten Phyllotaxy
				if (PhyllotaxyLocal.Flatten > 0.001f)
				{
					FVector CrossVector = FVector::CrossProduct(Bud.Direction.Apical,Bud.Direction.UpVector);
					float FlattenDot = FVector::DotProduct(NoAxilApicalDirection,Bud.Direction.UpVector);
					float CrossDot = FVector::DotProduct(NoAxilApicalDirection,CrossVector);
					if (CrossDot < 0)
					{
						FlattenDot *= -1;
					}
					RotationAxis = Bud.Direction.Apical;
					RotationDegree = FMath::DegreesToRadians((PhyllotaxyLocal.Flatten * 90) * FlattenDot);
					Rotation = FQuat(RotationAxis,RotationDegree);
					BaseApicalDirection = Rotation.RotateVector(BaseApicalDirection);
					BaseAxillaryDirection = Rotation.RotateVector(BaseAxillaryDirection);
					BaseUpVector = Rotation.RotateVector(BaseUpVector);
				}

				//Adjust Directions for phototropism
				FRandomStream RandomStream(i + 298);
				float Random = RandomStream.FRand();
				RotationDegree = FMath::DegreesToRadians(RandomAngleLocal.Axillary);
				FVector AdjustedDirection = SampleDirectionCone(BaseApicalDirection,RotationDegree,Random, Random);
				AdjustedDirection = FMath::Lerp(AdjustedDirection,PhototropicDirection,PhototropismLocal.Axillary);
				AdjustedDirection.Normalize();

				RotationDihedral = FQuat::FindBetweenVectors(BaseApicalDirection,AdjustedDirection);

				BaseApicalDirection = RotationDihedral.RotateVector(BaseApicalDirection);
				BaseAxillaryDirection = RotationDihedral.RotateVector(BaseAxillaryDirection);
				BaseUpVector = RotationDihedral.RotateVector(BaseUpVector);

				//Create New Sprouts
				FVector OldPosition = Sprout->Position;
				FVector NewPosition = OldPosition + (BaseApicalDirection * Sprout->NextAxialElongations[i]);

				float ParentDot = FVector::DotProduct(BaseApicalDirection, Bud.Direction.Apical);
				float AdjustedLateralMultiplier = Bud.LateralMeristem.Multiplier * (1/float(NumTriggered));
				float LateralMultiplier = FMath::Lerp(Bud.LateralMeristem.Multiplier,AdjustedLateralMultiplier,LateralParams.WhorledImpact);
				
				// ------------- Set New Attributes --------------//
				UPVGrowerPoint* NewPoint = NewObject<UPVGrowerPoint>(Skeleton, UPVGrowerPoint::StaticClass(), NAME_None, RF_Transactional);
				//int NewMeristem = addpoint(0,newPos);
				//int SourceInternodePrim = pointprims(0,@ptnum)[0];
				//addvertex(0,sourceInternodePrim,newMeristem);
				NewPoint->bNewBud = true;
				NewPoint->Position = NewPosition;
				// Set New Shoot Attributes
				NewPoint->Bud.Status = FPVBudStatus{1,0,0,0,1,0,0,0,0,0};
				NewPoint->Bud.HarmoneLevels = FPVBudHarmoneLevels{1,1,Sprout->Bud.HarmoneLevels.Ethylene,BranchingLocal.RadicalAuxin,0,0};
				NewPoint->Bud.Development = FPVBudDevelopment{Sprout->Bud.Development.Generation + 1,0,0,0,0,0};
				NewPoint->Bud.Direction = FPVBudDirection{BaseApicalDirection, BaseAxillaryDirection, BaseApicalDirection, BaseApicalDirection, BaseApicalDirection, BaseUpVector};
				NewPoint->Bud.LateralMeristem = FPVBudLateralMeristem(0,LateralMultiplier,0,0,ParentDot,(Sprout->LengthFromRoot + Sprout->NextAxialElongations[0]),0);
				NewPoint->LengthFromRoot = NewPoint->Bud.LateralMeristem.RootDistance;

				if(Generation > 1)
				{
					NewPoint->LengthFromTrunk = FMath::Abs(NewPoint->LengthFromRoot - Sprout->NextAxialElongations[0]);
				}
				
				NewPoint->SeedInfo = Sprout->SeedInfo;
				NewPoint->Neighbors.Add(Sprout);
				Sprout->Neighbors.Add(NewPoint);

				check(Sprout->Primitive);
				UPVGrowerPrimitive* Primitive = NewObject<UPVGrowerPrimitive>(Skeleton, UPVGrowerPrimitive::StaticClass(), NAME_None, RF_Transactional);
				Primitive->BranchParentNumber = BranchNumber;
				Primitive->BranchSourceBudNumber = Bud.BudNumber;
				Primitive->PlantNumber = Sprout->Primitive->BranchNumber;
				Primitive->Parents = Parents;
				Primitive->PlantNumber=  Sprout->Primitive->PlantNumber;
				Primitive->bNewBranch = true;
				NewPoint->Primitive = Primitive;
				
				Skeleton->Points.Add(NewPoint);
				Skeleton->Primitives.Add(Primitive);

				Bud.Status.Dormant = 0;
				//i[]@budStatus[4] = 0;
				// Set Vector Arrays
				//NextApicalDirectionArray[i] = BaseApicalDirection;
				//NextAxillaryDirectionArray[i] = BaseAxillaryDirection;
				//NextUpVectorArray[i] = BaseUpVector;
			}
		}

		if (Sprout->Bud.Status.Codominant == 1)
		{
			CodominantGrowth(Sprout, Skeleton);
		}
	}
}

void FPVGrower::CodominantGrowth(UPVGrowerPoint* Sprout, UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::CodominantGrowth);
	SetApicalDirectionForCodominantSprout(Sprout);
	CodominantSprouting(Sprout, Skeleton);
}

void FPVGrower::SetApicalDirectionForCodominantSprout(UPVGrowerPoint* Sprout) const
{
    //if found Guide
    bool bFoundGuide = false; //TODO : Find guid in Sprout

	const auto& Bud = Sprout->Bud;
    //get the Generation, Phototropism and random angle arrays
    // Set Phyllotaxy
	int Generation = Bud.Development.Generation;
	FPVPhototropismParams PhototropismLocal;
	GetPhototropism(PhototropismLocal, Generation);
	FPVRandomAngleParams RandomAngleLocal;
	GetRandomAngle(RandomAngleLocal, Generation);

    //Based on bud light collision set the apical phototropism and its bias
    //Set Phototropism
    if (Bud.LightDetected.Collision == 1)
    {
        PhototropismLocal.Apical = 1;
        PhototropismLocal.ApicalBias = 0;
    }

    //for seed bud set the apical phototropism = 0
    if (Bud.Status.Seed == 1)
    {
        PhototropismLocal.Apical = 0;
    }

    //Get the Light direction vector
    FVector LightDirection = FMath::Lerp(Bud.Direction.LightOptimal, Bud.Direction.LightSubOptimal, PhototropismLocal.ApicalBias);

    //Set Apical Direction
    auto ApicalRandomAngle = FMath::DegreesToRadians(RandomAngleLocal.Apical);
    float RandomSeedLocal = Bud.BudNumber + RandomSeed + 28776;
	FRandomStream RandomStream(RandomSeedLocal);
	float RandomValue = RandomStream.FRand();
    FVector NextApicalDirection = SampleDirectionCone(Bud.Direction.Apical, ApicalRandomAngle, RandomValue, RandomValue);
	NextApicalDirection = FMath::Lerp(NextApicalDirection,LightDirection,PhototropismLocal.Apical);
	NextApicalDirection.Normalize();
    
    //Set Guide Direction
    if(bFoundGuide && GuideSettings.bUse)
    {
		NextApicalDirection = FMath::Lerp(NextApicalDirection,Bud.Direction.CurveGuide, GuideSettings.GuidFollowStrength);
	}

	Sprout->NextApicalDirection = NextApicalDirection;
}

void FPVGrower::CodominantSprouting(UPVGrowerPoint* Sprout, UPVGrowerData* Skeleton) const
{
	auto& Bud = Sprout->Bud;
    // Get Generation Based Arrays
	int Generation = Bud.Development.Generation;
	FPVPhyllotaxyParams PhyllotaxyLocal;
	GetPhyllotaxy(PhyllotaxyLocal, Generation);
    
    int32 NumTriggered = Bud.Status.NumTriggered;
    
    float CodominantRotationDegreeBase = FMath::DegreesToRadians(360.0/ NumTriggered);
    float CodominantAxilDegreeBase = -FMath::DegreesToRadians(PhyllotaxyLocal.CodominantAxilAngle);
    float CodominantBiasDegreeBase = -FMath::DegreesToRadians((90.0 - PhyllotaxyLocal.CodominantAxilAngle) * PhyllotaxyLocal.CodominantAxilBias);
	
    for (int i=0; i<NumTriggered; i++)
    {
        //vector codominantAxillaryDirection = axillaryDirection;
        //vector codominantUpVecDirection = upVecDirection;
        
        FVector AxilRotationAxis = FVector::CrossProduct(Sprout->NextApicalDirection,Bud.Direction.Axillary);
    	AxilRotationAxis.Normalize();
        FMatrix AxilRotationMatrix = FQuat(AxilRotationAxis, CodominantAxilDegreeBase).ToMatrix();
        FVector AxilAdjustedApicalDirection = AxilRotationMatrix.TransformVector(Bud.Direction.Axillary);
        
        FMatrix VectorDihedralMatrix = FQuat::FindBetweenNormals(Bud.Direction.Apical.GetSafeNormal(), AxilAdjustedApicalDirection.GetSafeNormal()).ToMatrix();
        FVector CodominantAxillaryDirection = VectorDihedralMatrix.TransformVector(Bud.Direction.Axillary);
        FVector CodominantUpVecDirection =  VectorDihedralMatrix.TransformVector(Bud.Direction.UpVector);
        
        float CodominantRotationDegree = CodominantRotationDegreeBase*i;
        FMatrix CodominantRotationMatrix = FQuat(Sprout->NextApicalDirection, CodominantRotationDegree).ToMatrix();
        FVector CodominantApicalDirection = CodominantRotationMatrix.TransformVector(AxilAdjustedApicalDirection);
        CodominantAxillaryDirection = CodominantRotationMatrix.TransformVector(CodominantAxillaryDirection);
        CodominantUpVecDirection = CodominantRotationMatrix.TransformVector(CodominantUpVecDirection);
        
        FVector BiasRotationAxis = FVector::CrossProduct(Sprout->NextApicalDirection,Bud.Direction.Axillary);
    	BiasRotationAxis.Normalize();
        FMatrix BiasRotationMatrix = FQuat(BiasRotationAxis, CodominantBiasDegreeBase).ToMatrix();
        FVector BiasAdjustedApicalDirection = BiasRotationMatrix.TransformVector(CodominantApicalDirection);
        CodominantAxillaryDirection = BiasRotationMatrix.TransformVector(CodominantAxillaryDirection);
        CodominantUpVecDirection = BiasRotationMatrix.TransformVector(CodominantUpVecDirection);
        
        FVector BaseApicalDirection = BiasAdjustedApicalDirection;
        FVector BaseAxillaryDirection = CodominantAxillaryDirection;
        FVector BaseUpVector = CodominantUpVecDirection;

    	//Create New Sprouts
		FVector OldPosition = Sprout->Position;
		FVector NewPosition = OldPosition + (BaseApicalDirection * Sprout->NextAxialElongations[i]);
    	int32 BranchNumber = Sprout->Primitive->BranchNumber;
    	TArray<int32> Parents = Sprout->Primitive->Parents;

		float ParentDot = FVector::DotProduct(BaseApicalDirection, Bud.Direction.Apical);
		float AdjustedLateralMultiplier = Bud.LateralMeristem.Multiplier * (1/float(NumTriggered));
		float LateralMultiplier = FMath::Lerp(Bud.LateralMeristem.Multiplier,AdjustedLateralMultiplier,LateralParams.WhorledImpact);
		
		// ------------- Set New Attributes --------------//
		UPVGrowerPoint* NewPoint = NewObject<UPVGrowerPoint>(Skeleton, UPVGrowerPoint::StaticClass(), NAME_None, RF_Transactional);
		//int NewMeristem = addpoint(0,newPos);
		//int SourceInternodePrim = pointprims(0,@ptnum)[0];
		//addvertex(0,sourceInternodePrim,newMeristem);
		NewPoint->bNewBud = true;
		NewPoint->Position = NewPosition;
		// Set New Shoot Attributes
		NewPoint->Bud.Status = FPVBudStatus{1,0,0,0,1,0,0,0,0,0};
		NewPoint->Bud.HarmoneLevels = FPVBudHarmoneLevels{1,1,Bud.HarmoneLevels.AxillaryInhibition,Bud.HarmoneLevels.Radical / 2.0f,0,0};
		NewPoint->Bud.Development = FPVBudDevelopment{Sprout->Bud.Development.Generation + 1,0,Bud.Development.BranchAge,0,0,0};
		NewPoint->Bud.Direction = FPVBudDirection{BaseApicalDirection, BaseAxillaryDirection, BaseApicalDirection, BaseApicalDirection, BaseApicalDirection, BaseUpVector};
		NewPoint->Bud.LateralMeristem = FPVBudLateralMeristem(0,LateralMultiplier,0,0,ParentDot,(Sprout->LengthFromRoot + Sprout->NextAxialElongations[0]),0);
    	NewPoint->LengthFromRoot = NewPoint->Bud.LateralMeristem.RootDistance;
    	if(Sprout->Bud.Development.Generation > 1)
    	{
    		NewPoint->LengthFromTrunk = FMath::Abs(NewPoint->LengthFromRoot - Sprout->NextAxialElongations[0]);
    	}
    	NewPoint->SeedInfo = Sprout->SeedInfo;
    	check(Sprout->Primitive);
    	NewPoint->Primitive = Sprout->Primitive;
    	Skeleton->Points.Add(NewPoint);
    	NewPoint->Neighbors.Add(Sprout);
    	Sprout->Neighbors.Add(NewPoint);
    		
    	if(i > 0)
    	{
    		UPVGrowerPrimitive* Primitive = NewObject<UPVGrowerPrimitive>(Skeleton, UPVGrowerPrimitive::StaticClass(), NAME_None, RF_Transactional);
    		Primitive->BranchParentNumber = BranchNumber;
    		Primitive->BranchSourceBudNumber = Bud.BudNumber;
    		Primitive->PlantNumber = Sprout->Primitive->BranchNumber;
    		Primitive->Parents = Parents;
    		Primitive->PlantNumber=  Sprout->Primitive->PlantNumber;
    		Primitive->bNewBranch = true;
    		NewPoint->Primitive = Primitive;
		
    		Skeleton->Primitives.Add(Primitive);
    	}

		Bud.Status.Dormant = 0;
    }
}

void FPVGrower::PostGrowth(UPVGrowerData* Skeleton) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::PostGrowth);
	// Set New Bud Number
	TArray<UPVGrowerPoint*> NewBuds = Skeleton->Points.FilterByPredicate([](UPVGrowerPoint* p)
	{
		return p->bNewBud;
	});

	uint32 NumberOfBuds = NewBuds.Num();

	for (UPVGrowerPoint* p : NewBuds)
	{
		check(p->Primitive);
		auto Primitive = p->Primitive;
		Skeleton->MaxBudNumber += 1;
		p->Primitive->BranchBuds.Add(Skeleton->MaxBudNumber);
		p->Bud.BudNumber = Skeleton->MaxBudNumber;
		//p->bNewBud = false;
	}

	// Set New Branch Number
	TArray<UPVGrowerPrimitive*> NewPrimitives = Skeleton->Primitives.FilterByPredicate([](UPVGrowerPrimitive* prim)
	{
		return prim->bNewBranch;
	});
	
	for (UPVGrowerPrimitive* prim : NewPrimitives)
	{
		Skeleton->MaxBranchNumber += 1;
		prim->BranchNumber = Skeleton->MaxBranchNumber;
		//prim->bNewBranch = false;
	}

	//Update the Primitive children for the new Branch
	for (auto NewPrimitive : NewPrimitives)
	{
		for (auto Parent : NewPrimitive->Parents)
		{
			if (Skeleton->Primitives.IsValidIndex(Parent - 1))
			{
				Skeleton->Primitives[Parent - 1]->Children.Add(NewPrimitive->BranchNumber);
			}
		}
	}

	/*for (auto Bud : NewBuds)
	{
		UE_LOG(LogProceduralVegetation, Log, TEXT("New Bud : %i"), Bud->Bud.BudNumber);
	}*/

	/*for (auto Point : Skeleton->Points)
	{
		Point->Neighbors.Sort();
		for(auto N : Point->Neighbors)
		{
			UE_LOG(LogProceduralVegetation, Log, TEXT("Bud : %i : AssignedNeighbor : %i"), Point->Bud.BudNumber, N->Bud.BudNumber);
		}

		TArray<UPlantSkeletonPoint*> Negibhours = FindNegibhours(Point, Skeleton);
		Negibhours.Sort();
		for(auto N : Negibhours)
		{
			UE_LOG(LogProceduralVegetation, Log, TEXT("Bud : %i : FoundNeighbor : %i"), Point->Bud.BudNumber, N->Bud.BudNumber);
		}
	}*/
	//
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Grower::FindNegibhoursForNewBuds);
		for (auto Bud : NewBuds)
		{
			auto CurrentBud = Bud;
			while (CurrentBud)
			{
				if (CurrentBud->Neighbors.Num() > 0)
				{
					CurrentBud->Neighbors[0]->bLateralAppend = true;
					CurrentBud = CurrentBud->Neighbors[0];
				}

				if (CurrentBud->Bud.Status.Seed == 1 || CurrentBud->Neighbors.Num() == 0)
				{
					CurrentBud = nullptr;
				}
			}
		}
	}

	for (auto Point : Skeleton->Points)
	{
		if (Point->bLateralAppend)
		{
				FPVLateralParams LateralElongationLocal = LateralParams;
			FPVBranchingParams BranchingLocal = Branching;

			if (Point->Bud.Development.Generation > 1)
			{
				//LateralElongationLocal = LateralElongationChild;
				BranchingLocal = BranchingChild;
			}

			float Elongation = LateralElongationLocal.Elongation;
			float SeedScaleAdjustedLateralElongation = Elongation * Point->SeedInfo.PScaleRatio;
			Elongation = FMath::Lerp(Elongation, SeedScaleAdjustedLateralElongation, LateralElongationLocal.SeedScaleEffect);

			Elongation *= Point->Bud.LateralMeristem.Multiplier;
			Point->Bud.LateralMeristem.LateralMeristem += Elongation;
			Point->Bud.Development.RelativeBudAge += 1;

			Point->Bud.HarmoneLevels.Apical = FMath::Lerp(Point->Bud.HarmoneLevels.Apical,0,BranchingLocal.AuxinFalloff);
			Point->Bud.HarmoneLevels.Axillary = FMath::Lerp(Point->Bud.HarmoneLevels.Axillary,0,0.1);
			Point->Bud.HarmoneLevels.AxillaryInhibition = FMath::Lerp(Point->Bud.HarmoneLevels.AxillaryInhibition,0,0.1);
			Point->Bud.HarmoneLevels.Ethylene += LeafGrowth.Ethylene;
		}
		else if (Point->bNewBud)
		{
			Point->Bud.Development.RelativeBudAge += 1;
		}
		else if (Point->Bud.Status.Inactive == 1)
		{
			float Ethylene = LeafGrowth.Ethylene;
			Ethylene *= 0.5;
			Point->Bud.HarmoneLevels.Ethylene += FMath::Clamp(Ethylene,0,1);
		}

		//Point->bNewBud = false;
		//Point->bLateralAppend = false;
	}

	for (UPVGrowerPrimitive* prim : NewPrimitives)
	{
		//prim->bNewBranch = false;
		TArray<int32> Point;
		auto PointIndex = prim->BranchSourceBudNumber - 1;

		if (Skeleton->Points.IsValidIndex(PointIndex) && Skeleton->Points[PointIndex])
		{
			Point.Add((int32)Skeleton->Points[PointIndex]->Bud.BudNumber);
		}
		
		prim->BranchBuds.Insert(Point,0);
	}
}

void FPVGrower::ApplyGravity(UPVGrowerData* Skeleton) const
{
	ApplyDavinciWeight(Skeleton);
	ApplyGravityWeight(Skeleton);
}

void FPVGrower::ApplyDavinciWeight(UPVGrowerData* Skeleton) const
{
	TArray<int> RootBudNumbers;
	TArray<float> RootBudDavinciMeristemArray;
	int BudNumber = 0;
	
	for (auto Primitive : Skeleton->Primitives)
	{
		TArray<int32> Points = Primitive->BranchBuds;
		Algo::Reverse(Points);

		float DavinciMeristem = 0;
		
		for (auto BranchPoint : Points)
		{
			int PointIndex = BranchPoint - 1;
			if (Skeleton->Points.IsValidIndex(PointIndex))
			{
				UPVGrowerPoint* Point = Skeleton->Points[PointIndex];
				FPVBud& Bud = Point->Bud;

				FPVGrowerGravityParams GravityParamsLocal = GravityParams;
				float LateralElongation = LateralParams.Elongation;
				float LateralMultiplier = Bud.LateralMeristem.Multiplier;
				float LateralElongationSeedScaleEffect = LateralParams.SeedScaleEffect;
				float SeedScaleRatio = Point->SeedInfo.PScaleRatio;

				float SeedScaleAdjustedLateralElongation = LateralElongation * SeedScaleRatio;
				LateralElongation = FMath::Lerp(LateralElongation, SeedScaleAdjustedLateralElongation, LateralElongationSeedScaleEffect);
				float LateralMeristem = LateralElongation * LateralMultiplier;
				DavinciMeristem += LateralMeristem;

				// Get Root Meristem
				BudNumber = Bud.BudNumber;
				int BudNumberArrayPosition = RootBudNumbers.Find(BudNumber);
				if (BudNumberArrayPosition >= 0)
				{
					float RootBudDavinciMeristem = RootBudDavinciMeristemArray[BudNumberArrayPosition];
					DavinciMeristem += RootBudDavinciMeristem;
				}
        
				// Set Meristem
				Bud.LateralMeristem.Davinci = DavinciMeristem;
			}
		}

		RootBudNumbers.Add(BudNumber);
		RootBudDavinciMeristemArray.Add(DavinciMeristem);
	}
}

void GetAdjustedMeristem(UPVGrowerPoint* Point, FPVPointGravityAttribute& GravityAttribute)
{
	FPVBud& Bud = Point->Bud;
	float Segment_length = 0;
	
	if (Point->Neighbors.Num() > 0)
	{
		FVector NeighbourPos = Point->Neighbors[0]->Position;
		Segment_length = FVector::Dist(NeighbourPos , Point->Position);
	}
	
	float AdjustedLateralMeristem = Bud.LateralMeristem.LateralMeristem * Segment_length;
	GravityAttribute.Weight = AdjustedLateralMeristem;
	GravityAttribute.Radius = Bud.LateralMeristem.LateralMeristem;
}

void GravityOverride(const FPVGrowerGravityParams& GravityParams, UPVGrowerPoint* Point, FPVPointGravityAttribute& GravityAttribute)
{
	float GravityOverride = 1;
	
	/*if (GuideSettings.bUse)
	{    
		float Found_guide = point(0,"foundGuide",PT);
		float Guide_gravity_override = GuideSettings.GuideGravityOverride;
		GravityOverride = 1- (Found_guide * Guide_gravity_override);
	}*/

	FPVBud& Bud = Point->Bud;
	int bInput = true;//inpointgroup(0,"Input_Grp",PT);
	if (Bud.Development.Generation == 1 || bInput)
	{
		float CellDensityCore = GravityParams.CellDensityCore;
		float CellDensityInput = GravityParams.CellDensityInput;
		float CellDensityModifier = 0;
		if (Bud.Development.Generation == 1 && bInput)
		{
			CellDensityModifier = FMath::Max(CellDensityCore,CellDensityInput);
		}
		else if (Bud.Development.Generation == 1)
		{
			CellDensityModifier = CellDensityCore;
		}
		else if (bInput)
		{
			CellDensityModifier = CellDensityInput;
		}
		
		GravityOverride = GravityOverride * ( 1 - CellDensityModifier);
	}
    
	if (!Point->bLateralAppend && !Point->bNewBud)
	{
		GravityOverride = 0;
	}

	GravityAttribute.GravityOverride = GravityOverride;
}

void FPVGrower::ApplyGravityWeight(UPVGrowerData* Skeleton) const
{
	TArray<FPVPointGravityAttribute> GravityAttributes;
	//int PointIndex = 0;
	for (auto Point : Skeleton->Points)
	{
		FPVPointGravityAttribute PointGravityAttribute;
		FPVBud& Bud = Point->Bud;
		GetAdjustedMeristem(Point, PointGravityAttribute);
		GravityOverride(GravityParams, Point, PointGravityAttribute);
		
		PointGravityAttribute.Generation = Bud.Development.Generation;
		PointGravityAttribute.BudAge = Bud.Development.BudAge;
		PointGravityAttribute.LeafWeight = Bud.HarmoneLevels.Ethylene < LeafGrowth.EthyleneThreshold ? (GravityParams.LeafWeight * 0.1) : 0;
		//UE_LOG(LogProceduralVegetation, Log, TEXT("LeafWeight %f for BudNumber %i  Bud.HarmoneLevels.Ethylene %f Leaf Growth Ethylene %f Param LeafWeight %f"), PointGravityAttribute.LeafWeight,Bud.BudNumber, Bud.HarmoneLevels.Ethylene, LeafGrowth.Ethylene, GravityParams.LeafWeight);
		PointGravityAttribute.Position = Point->Position;
		PointGravityAttribute.Direction = Bud.Direction.Apical;
		PointGravityAttribute.Up = Bud.Direction.UpVector;
		PointGravityAttribute.Length = 0.0;
		PointGravityAttribute.ChildPoints.Add(Bud.BudNumber);
		GravityAttributes.Add(PointGravityAttribute);
		//PointIndex++;
	}

	AttributeAccumulation(Skeleton, GravityAttributes);
	ComputeGravity(Skeleton, GravityAttributes);
	UpdatePositions(Skeleton, GravityAttributes);
	RealignVectors(Skeleton);
	
	/*TArray<int32> BrokenPrimitives;
	GravityBreakRoot(Skeleton,BrokenPrimitives);
	RemoveBrokenBranches(Skeleton,BrokenPrimitives);*/
}

void FPVGrower::ComputeGravity(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes) const
{
	auto Primitives = Skeleton->Primitives;
	//Algo::Reverse(Primitives);
	
	for (auto Primitive : Primitives)
	{
		TArray<int32> Points = Primitive->BranchBuds;
		check(Points.Num() > 0)

		for (int32 i = 0; i <  Points.Num(); i++)
		{
			int32 PointIndex = Points[i] - 1;
			//UE_LOG(LogProceduralVegetation, Log, TEXT("BudNumber : %i") , PointIndex + 1);
			if (!GravityAttributes.IsValidIndex(PointIndex))
			{
				continue;
			}

			FPVPointGravityAttribute& CurrentAttribute = GravityAttributes[PointIndex];
			FPVPointGravityAttribute AttributeToUse = CurrentAttribute;

			if (Points.IsValidIndex(i + 1) && GravityAttributes.IsValidIndex(Points[i + 1] -1))
			{
				AttributeToUse.Direction = GravityAttributes[Points[i + 1] -1].Position - AttributeToUse.Position;
			}
			else if (i == Points.Num() - 1 && Points.IsValidIndex(i - 1) && GravityAttributes.IsValidIndex(Points[i - 1] -1))
			{
				AttributeToUse.Direction = AttributeToUse.Position - GravityAttributes[Points[i - 1] - 1].Position;
			}
			AttributeToUse.Direction.Normalize();
			
			if (Points.IsValidIndex(i-1) && GravityAttributes.IsValidIndex(Points[i - 1] -1))
			{
				AttributeToUse.Up = (i != 1) ? GravityAttributes[Points[i - 1] -1].Up : AttributeToUse.Up;
				AttributeToUse.Direction = (i != Points.Num() -1 && GravityAttributes.IsValidIndex(Points[i + 1] -1)) ? (CurrentAttribute.Position - GravityAttributes[Points[i - 1] -1].Position).GetSafeNormal() :
					(GravityAttributes[Points[i - 1] -1].Position - CurrentAttribute.Position).GetSafeNormal();
			}
			
			if (i == 0 && Points.IsValidIndex(i+1) && GravityAttributes.IsValidIndex(Points[i + 1] -1))
			{
				FPVPointGravityAttribute& NextGravityAttribute = GravityAttributes[Points[i + 1] -1];
				AttributeToUse.Up = NextGravityAttribute.Up;
				AttributeToUse.Weight = NextGravityAttribute.Weight;
				AttributeToUse.Length = NextGravityAttribute.Length;
				AttributeToUse.BudAge = NextGravityAttribute.BudAge;
				AttributeToUse.ChildPoints = NextGravityAttribute.ChildPoints;
			}

			FQuat Quat = CreateGravityMatrix(AttributeToUse);
			RotateChildPoints(GravityAttributes, CurrentAttribute, Quat);
		}
	}
}

FQuat FPVGrower::CreateGravityMatrix(const FPVPointGravityAttribute& Attribute) const
{
	float GravityDot = FMath::GetMappedRangeValueClamped(FVector2D(0,1), FVector2D(1,0), FMath::Abs(FVector::DotProduct(Attribute.Direction, FVector(0, 0, -1))));
	GravityDot = FMath::Clamp(FMath::Acos(1 - GravityDot),0,1);
	const float ClampedLength = FMath::Clamp(Attribute.Length,0.0001,Attribute.Length);
	const float AdjustedLength = ClampedLength * GravityDot;
    
	const float RelativeAge = FMath::GetMappedRangeValueClamped(FVector2f(0,GravityParams.CellDevelopmentTime), FVector2f(0,1) ,Attribute.BudAge);
	//UE_LOG(LogProceduralVegetation, Log, TEXT("RelativeAge %f BudAge %i CellDevTime %f") , RelativeAge, Attribute.BudAge, GravityParams.CellDevelopmentTime);
	const float ModulusOfElasticity = FMath::GetMappedRangeValueClamped(FVector2f(0,1),FVector2f(GravityParams.CellDensity.GetLowerBoundValue(),GravityParams.CellDensity.GetUpperBoundValue()) , RelativeAge);
	const float PointLoad = ((Attribute.Weight * GravityParams.CellWeight) + Attribute.LeafWeight) * (GravityParams.GravitationalForce * Attribute.GravityOverride);
	//UE_LOG(LogProceduralVegetation, Log, TEXT("PointLoad %f") , PointLoad);
	
	//UE_LOG(LogProceduralVegetation, Log, TEXT("Weight %f Cell Weight %f LeafWeight %f GForce %f GOverride %f") , Attribute.Weight, GravityParams.CellWeight, Attribute.LeafWeight, GravityParams.GravitationalForce, Attribute.GravityOverride);
	const float MomentOfInertia = FMath::Pow(0.5 * PI * Attribute.Radius,4);
	//UE_LOG(LogProceduralVegetation, Log, TEXT("Radius %f"), Attribute.Radius);
    
	const float Force = FMath::Pow((PointLoad * AdjustedLength), 3);
	const float Resistance = 3 * (ModulusOfElasticity * MomentOfInertia);
	const float Displacement = Force / Resistance;

	//UE_LOG(LogProceduralVegetation, Log, TEXT("Force %f Resistance %f ModulusOfElasticity %f MomentOfInertia %f PointLoad %f AdjustedLength %f"), Force, Resistance,ModulusOfElasticity, MomentOfInertia, PointLoad, AdjustedLength);
	//UE_LOG(LogProceduralVegetation, Log, TEXT("Displacement %f Segment Length : %f Displacement / Seg length : %f Asin %f"), Displacement, Attribute.Length , Displacement / Attribute.Length , FMath::Asin(Displacement / Attribute.Length));
	
	FVector RotationAxis = FVector::CrossProduct(Attribute.Direction,FVector(0, 0,-1));
	RotationAxis.Normalize();
	
	float RotationAngle = FMath::Clamp(FMath::Asin(Displacement/ClampedLength),0,0.5);
	//UE_LOG(LogProceduralVegetation, Log, TEXT("Gravity:: Dir %s RotationAxis : %s RotationAngle : %f"), *Attribute.Direction.ToString(), *RotationAxis.ToString() , RotationAngle);
	return FQuat(RotationAxis, RotationAngle);
}

void FPVGrower::RotateChildPoints(TArray<FPVPointGravityAttribute>& GravityAttributes, FPVPointGravityAttribute& Attribute,const FQuat& Quat) const
{
	TArray<int> ChildPoints = Attribute.ChildPoints;
	//Algo::Reverse(ChildPoints);
	for (int i=ChildPoints.Num() -2 ; i >= 0; i--)
	{
		const int Point = ChildPoints[i] - 1;
		//UE_LOG(LogProceduralVegetation, Log, TEXT("Gravity::RotateChildPoints Child BudNumber %i Quat %s"), Point + 1 , *Quat.ToString());
		if (GravityAttributes.IsValidIndex(Point))
		{
			FPVPointGravityAttribute& ChildAttribute = GravityAttributes[Point];
			const FVector AdjustedPos = Quat.RotateVector(ChildAttribute.Position - Attribute.Position) + Attribute.Position;
			const FVector AdjustedDir = Quat.RotateVector(ChildAttribute.Direction);
			const FVector AdjustedUp = Quat.RotateVector(ChildAttribute.Up);
			const float InDot = FVector::DotProduct(ChildAttribute.Direction.GetSafeNormal(),{ 0, 1, 0});
			const float OutDot = FVector::DotProduct(AdjustedDir.GetSafeNormal(),{0, 1, 0}) - 0.001;
            
			if (OutDot > InDot && InDot < 0)
			{
				ChildAttribute.Weight = 2;
			}
			
			ChildAttribute.Position = AdjustedPos;
			ChildAttribute.Direction = AdjustedDir;
			ChildAttribute.Up = AdjustedUp;
		}
	}
}

void FPVGrower::UpdatePositions(UPVGrowerData* Skeleton,const TArray<FPVPointGravityAttribute>& GravityAttributes) const
{
	for (int32 i = 0; i <  Skeleton->Points.Num(); i++)
	{
		if (GravityAttributes.IsValidIndex(i))
		{
			Skeleton->Points[i]->Position = GravityAttributes[i].Position;
		}
	}
}

TArray<TObjectPtr<UPVGrowerPrimitive>> GetBranchPrimitives(UPVGrowerData* Skeleton)
{
	TMap<TObjectPtr<UPVGrowerPrimitive>, int32> Parents;
	Parents.Reserve(Skeleton->Primitives.Num());
	TArray<TObjectPtr<UPVGrowerPrimitive>> Primitives;
	for (int i=0; i<Skeleton->Primitives.Num(); i++)
	{
		TArray<int> BranchParents = Skeleton->Primitives[i]->Parents;
		Parents.FindOrAdd(Skeleton->Primitives[i], BranchParents.Num());        
	}

	Parents.ValueSort([](int32 a, int32 b)
	{
		return a < b;
	});
	
	Parents.GetKeys(Primitives);
	return Primitives;
}

void FPVGrower::AttributeAccumulation(UPVGrowerData* Skeleton, TArray<FPVPointGravityAttribute>& GravityAttributes) const
{
	auto Primitives = GetBranchPrimitives(Skeleton);
	for (auto Primitive : Primitives)
	{
		TArray<int32> Points = Primitive->BranchBuds;
		Algo::Reverse(Points);

		check(Points.Num() > 0)
		FVector PrevPos = GravityAttributes[Points[0] - 1].Position;
		float PrevWeight = 0.0f;
		float PrevLeafWeight = 0.0f;
		bool  bHitGround = false;
		TArray<int> PrevChildPTs;

		int J = 0;
		for (auto BranchPoint : Points)
		{
			int PointIndex = BranchPoint - 1;
			int NextPointIndex = INDEX_NONE;
			if(Points.IsValidIndex(J + 1))
			{
				NextPointIndex = Points[J + 1] - 1;
			}
			//UE_LOG(LogProceduralVegetation, Log, TEXT("AttributeAccumulation Point %i"), BranchPoint);
			if (Skeleton->Points.IsValidIndex(PointIndex) && GravityAttributes.IsValidIndex(PointIndex))
			{
				UPVGrowerPoint* Point = Skeleton->Points[PointIndex];
				FPVBud& Bud = Point->Bud;

				TArray<int> CurrChildPTs = GravityAttributes[PointIndex].ChildPoints;
				//PrevChildPTs = PointIndex == Points[0] ? CurrChildPTs : PrevChildPTs.Add(CurrChildPTs[0]);//concat(prev_child_PTs, " ", curr_child_PTs);;
				if (J == 0)
				{
					PrevChildPTs = CurrChildPTs;
				}
				else
				{
					for (auto Child : CurrChildPTs)
					{
						PrevChildPTs.AddUnique(Child);
					}
				}
				FVector CurrPos = GravityAttributes[PointIndex].Position;
				float CurrLength = (CurrPos - PrevPos).Length();
				int RootPT = GravityAttributes[PointIndex].Generation == 1 && PointIndex == Points[Points.Num() -1] - 1 ? 1 : 0;
				//int hit_ground_behaviour = chi("../../hitGroundBehaviour");            
                        
				if (RootPT == 0 && CurrPos.Z < (AxialParams.Elongation*0.5) && GravityParams.HitGroundBehaviour == EPVHitGroundBehaviour::Deflect)
				{
					GravityAttributes[PointIndex].LeafWeight = 0;
					bHitGround = true;
					if (CurrPos.Z < 0 && GravityAttributes.IsValidIndex(NextPointIndex))
					{
						FVector NextPos = GravityAttributes[NextPointIndex].Position;
						FVector Dir = CurrPos - NextPos;
						FVector FlatDir = FVector(Dir.X,0,Dir.Z) * Dir.Length();
						FlatDir.Normalize();
						GravityAttributes[PointIndex].Position = NextPos + FlatDir;
						// pos_arr[PRPT].y = 0;
					}
				}

				float AccumulatedWeight = 0.0f;
				float AccumulatedLeafWeight = 0.0f;
				if (!bHitGround)
				{
					AccumulatedWeight = GravityAttributes[PointIndex].Weight + PrevWeight;
					//UE_LOG(LogProceduralVegetation, Log, TEXT("AccumulatedWeight %f Weight %f PrevWeight %f"), AccumulatedWeight, GravityAttributes[PointIndex].Weight, PrevWeight);
					AccumulatedLeafWeight = GravityAttributes[PointIndex].LeafWeight + (PrevLeafWeight/ (J+1*2));
				}
            
				PrevPos = CurrPos;
				PrevWeight = AccumulatedWeight;
				PrevLeafWeight = AccumulatedLeafWeight;        
				GravityAttributes[PointIndex].Weight = AccumulatedWeight;
				GravityAttributes[PointIndex].Length = CurrLength;
				GravityAttributes[PointIndex].ChildPoints = PrevChildPTs;
				FString ChildStr = "";
				for (auto Child : PrevChildPTs)
				{
					ChildStr = FString::Format(TEXT("{0} {1}"), {ChildStr, Child});
				}
				//UE_LOG(LogProceduralVegetation, Log , TEXT("ChildPoints[%i] %s"), PointIndex, *ChildStr)
				J++;
			}
		}

	}
}

void FPVGrower::RealignVectors(UPVGrowerData* Skeleton) const
{
	auto Primitives = GetBranchPrimitives(Skeleton);
	for (auto Primitive : Primitives)
	{
		TArray<int32> Points = Primitive->BranchBuds;
		check(Points.Num() > 0)

		for (int32 i = 0; i <  Points.Num(); i++)
		{
			int Point = Points[i] - 1;
			//int curr_PT = Skeleton->Points[PointIndex];
			int PrevPoint = Points.IsValidIndex(i-1) ? Points[i -1] - 1 : Point;
			FVector CurrPos = Skeleton->Points[Point]->Position;
			FVector PrevPos = Skeleton->Points.IsValidIndex(PrevPoint) ? Skeleton->Points[PrevPoint]->Position : FVector::Zero();
			FVector NewApical = (CurrPos - PrevPos).GetSafeNormal();
			auto& Bud = Skeleton->Points[Point]->Bud;
			//FVector Direction_arr[] = point(0,"budDirection",curr_PT);
			//int status_arr[] = point(0,"budStatus",curr_PT);
			//int seed_PT = status_arr[3];
			if (Bud.Status.Seed == 1)
			{
				continue;
			}
			FVector& Apical = Bud.Direction.Apical;
			FQuat AlignDihedral = FQuat::FindBetweenVectors(Apical, NewApical);
			Apical = NewApical;
			Bud.Direction.Axillary = AlignDihedral.RotateVector(Bud.Direction.Axillary);
			Bud.Direction.UpVector =  AlignDihedral.RotateVector(Bud.Direction.UpVector);
		}
	}
}

void FPVGrower::GravityBreakRoot(UPVGrowerData* Skeleton, TArray<int32>& BrokenPrimitives) const
{
	for (int i=0; i<Skeleton->Primitives.Num(); i++)
	{
		auto Primitive = Skeleton->Primitives[i];
		int PointInex = INDEX_NONE;
		int FirstPointIndex = INDEX_NONE;
		if (Primitive->BranchBuds.IsValidIndex(0) && Primitive->BranchBuds.IsValidIndex(1))
		{
			PointInex = Primitive->BranchBuds[0] - 1;
			FirstPointIndex = Primitive->BranchBuds[1] - 1;
		}

		bool bIgnoreBreak = false;
		UPVGrowerPoint* RootPoint = nullptr;
		UPVGrowerPoint* FirstPoint = nullptr;
		if (PointInex != INDEX_NONE && FirstPointIndex != INDEX_NONE
			&& Skeleton->Points.IsValidIndex(PointInex) && Skeleton->Points.IsValidIndex(FirstPointIndex))
		{
			RootPoint = Skeleton->Points[PointInex];
			FirstPoint = Skeleton->Points[FirstPointIndex];
			bIgnoreBreak = RootPoint->IgnoreGravityBreak > 0.5;
		}

		if (!bIgnoreBreak && RootPoint && FirstPoint)
		{
			FPVBud& RootBud = RootPoint->Bud;
			FPVBud& FirstBud = FirstPoint->Bud;
			
			float GravityParentChildDot = FVector::DotProduct(FirstBud.Direction.Apical, RootBud.Direction.Apical);
			float GravitationalPressure = FirstBud.LateralMeristem.ParentDot - GravityParentChildDot;
			GravitationalPressure += (FirstBud.LateralMeristem.Degredation * 1);
        
			if (GravitationalPressure > (1 - GravityParams.BranchWeightBreakThreshold))
			{
				BrokenPrimitives.Add(i);
			}
		}
	}
}

void FPVGrower::RemoveBrokenBranches(UPVGrowerData* Skeleton,const TArray<int32>& BrokenPrimitives) const
{
	TArray<UPVGrowerPrimitive*> RemovedBranches;
	for (int i=0; i<BrokenPrimitives.Num(); i++)
	{
		auto PrimitiveIndex = BrokenPrimitives[i];
		if (Skeleton->Primitives.IsValidIndex(PrimitiveIndex))
		{
			auto Primitive = Skeleton->Primitives[PrimitiveIndex];
			TArray<int32>& BranchChildren = Primitive->Children;
			TArray<int32>& BranchParent = Primitive->Parents;

			RemovedBranches.AddUnique(Primitive);

			for (int j=0; j<BranchChildren.Num(); j++)
			{
				int ChildBranchNumber = BranchChildren[j];
				auto ChildPrimitive = Skeleton->Primitives.FindByPredicate([ChildBranchNumber](UPVGrowerPrimitive* Primitive)
				{
					return Primitive->BranchNumber == ChildBranchNumber;
				});

				if (ChildPrimitive)
				{
					RemovedBranches.AddUnique(*ChildPrimitive);
				}
			}

			for (int j=0; j<BranchParent.Num(); j++)
			{
				//Form all Parents remove this child
				int ParentBranchNumber = BranchParent[j];
				auto ParentPrimitive = Skeleton->Primitives.FindByPredicate([ParentBranchNumber](UPVGrowerPrimitive* Primitive)
				{
					return Primitive->BranchNumber == ParentBranchNumber;
				});

				if (ParentPrimitive)
				{
					(*ParentPrimitive)->Children.RemoveAll([Primitive](int32 BranchNumber)
					{
						return BranchNumber == Primitive->BranchNumber;
					});
				}
			}
		}
	}

	for (auto RemovedBranch : RemovedBranches)
	{
		Skeleton->Primitives.Remove(RemovedBranch);
	}

	//TODO : Also need to remove the points
}

void FPVGrower::RemoveBrokenPoints(UPVGrowerData* Skeleton) const
{
	/*for (auto Prim : Skeleton->Primitives)
	{
		auto Points = Prim->BranchBuds;
		TArray<int32> UnbrokenPoints = FindNonBrokenBuds(Skeleton,Points);
		if (UnbrokenPoints.Num() >= Points.Num())
		{
			continue;
		}
	}*/
}

TArray<int32> FPVGrower::FindNonBrokenBuds(UPVGrowerData* Skeleton, TArray<int32> PrimPoints) const
{
	TArray<int32> UnbrokenPTs;

	if (PrimPoints.Num() < 2)
	{
		return UnbrokenPTs;
	}
	
	UnbrokenPTs = { PrimPoints[0], PrimPoints[1]};

	for (int i=2; i<PrimPoints.Num(); i++)
	{
		int PrevPTIndex = PrimPoints[i-1] -1;
		check(Skeleton->Points.IsValidIndex(PrevPTIndex));
		UPVGrowerPoint* PrevPoint = Skeleton->Points[PrevPTIndex];
		check(PrevPoint);
		FPVBud& PrevBud = PrevPoint->Bud;
		
		if ( PrevBud.Status.Codominant == 1 || /*found_guide==1 || */ PrevPoint->IgnoreGravityBreak > 0.5)
		{
			UnbrokenPTs.AddUnique(PrevPTIndex);
			continue;
		}

		int CurrentPTIndex = PrimPoints[i] -1;
		check(Skeleton->Points.IsValidIndex(CurrentPTIndex));
		UPVGrowerPoint* CurrentPoint = Skeleton->Points[CurrentPTIndex];
		check(CurrentPoint);
		FPVBud& CurrentBud = PrevPoint->Bud;
		       
		float GravityDot = FVector::DotProduct(CurrentBud.Direction.Apical,PrevBud.Direction.Apical);
		float Degradation = AgeSenescence.Mode == EPVAbscissionMode::Degrade ? PrevBud.LateralMeristem.Degredation : 0;
		GravityDot -= Degradation;
        
		if (GravityDot > GravityParams.BranchWeightBreakThreshold)
		{
			UnbrokenPTs.AddUnique(PrevPTIndex);
		}        
		else
		{
			break;
		}
        
	}
	return UnbrokenPTs;
}

void FPVGrower::OnGrowthCycleEnd(UPVGrowerData* Skeleton) const
{
	for (auto Point : Skeleton->Points)
	{
		Point->bNewBud = false;
		Point->bLateralAppend = false;
	}
	
	for(auto Primitive : Skeleton->Primitives)
	{
		Primitive->bNewBranch = false;
	}
}

void FPVGrower::GetPhyllotaxy(FPVPhyllotaxyParams& OutPhyllotaxy, int Generation) const
{
	if (Generation > 1 && !bChildPhyllotaxySameAsParent)
	{
		OutPhyllotaxy = PhyllotaxyChild;
		return;
	}

	OutPhyllotaxy = Phyllotaxy;
}

void FPVGrower::GetBranching(FPVBranchingParams& OutBranching, int Generation) const
{
	if (Generation > 1 && !bChildBranchingConditionSameAsParent)
	{
		OutBranching = BranchingChild;
		return;
	}

	OutBranching = Branching;
}

void FPVGrower::GetPhototropism(FPVPhototropismParams& OutPhototropism, int Generation) const
{
	if (Generation > 1 && !bChildPhototropismSameAsParent)
	{
		OutPhototropism = PhototropismChild;
		return;
	}

	OutPhototropism = Phototropism;
}

void FPVGrower::GetRandomAngle(FPVRandomAngleParams& OutRandomAngle, int Generation) const
{
	if (Generation > 1 && !bChildRandomAngleSameAsParent)
	{
		OutRandomAngle = RandomAngleChild;
		return;
	}

	OutRandomAngle = RandomAngle;
}

#undef LOCTEXT_NAMESPACE
