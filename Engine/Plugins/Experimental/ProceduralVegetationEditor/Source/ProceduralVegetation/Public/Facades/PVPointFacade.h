// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IShrinkableFacade.h"
#include "GeometryCollection/ManagedArrayAccessor.h"

namespace PV::Facades
{
	/**
	 * FPointFacade is used to access and manipulate the Point Group data from the ProceduralVegetation's FManagedArrayCollection
	 * Only add the frequently used Point attributes and their access to this facade, for the specific access write a new facade
	 */
	class PROCEDURALVEGETATION_API FPointFacade final : public IShrinkable
	{
	public:
		FPointFacade(FManagedArrayCollection& InCollection);
		FPointFacade(const FManagedArrayCollection& InCollection);

		bool IsValid() const;

		virtual int32 GetElementCount() const override;

		const FVector3f& GetPosition(int32 Index) const;

		float GetLengthFromRoot(int32 Index) const;

		float GetLengthFromSeed(int32 Index) const;

		float GetPointScaleGradient(int32 Index) const;

		float GetHullGradient(int32 Index) const;

		float GetMainTrunkGradient(int32 Index) const;

		float GetGroundGradient(int32 Index) const;
		
		float GetPointScale(int32 Index) const;

		void SetPointScale(int32 Index, float InPointScale);

		int32 GetBudNumber(int32 Index) const;

		void SetBudNumber(int32 Index, int32 InBudNumber);

		const TArray<float>& GetBudLightDetected(int32 Index) const;

		void SetBudLightDetected(int32 Index, TArray<float> InBudLightDetected);

		const TArray<int>& GetBudDevelopment(int32 Index) const;
		
		void SetBudDevelopment(int32 Index, TArray<int> InBudDevelopment);

		int32 GetBudGeneratation(int32 Index) const;

		int32 GetBudAge(int32 Index) const;

		int32 GetBudBranchAge(int32 Index) const;

		const TArray<FVector3f>& GetBudDirection(int32 Index) const;

		void SetBudDirections(int32 Index, TArray<FVector3f> InBudDirections);

		const TArray<float>& GetBudHormoneLevels(int32 Index) const;

		void SetBudHormoneLevels(int32 Index, TArray<float> InBudHormoneLevels);

		float GetBranchGradient(int32 Index) const;

		void SetBranchGradient(int32 Index, float InBranchGradient);

		float GetPlantGradient(int32 Index) const;

		void SetPlantGradient(int32 Index, float InPlantGradient);

		float GetNjordPixelIndex(int32 Index) const;

		void SetNjordPixelIndex(int32 Index, float InNjordPixelIndex);

		float GetTextureCoordV(int32 Index) const;
		
		void SetTextureCoordV(int32 Index, float InTextureCoordV);
		
		float GetTextureCoordUOffset(int32 Index) const;
		
		void SetTextureCoordUOffset(int32 Index, float InTextureCoordUOffset);
		
		const FVector2f& GetURange(int32 Index) const;
		
		void SetURange(int32 Index, FVector2f InURange);

		TManagedArray<FVector3f>& ModifyPositions();
		
		TManagedArray<float>& ModifyPointScales();

		TManagedArray<float>& ModifyLengthFromRoots();
		
		TManagedArray<float>& ModifyLengthFromSeeds();
		
		TManagedArray<float>& ModifyNjordPixelIDs();

		const TManagedArray<FVector3f>& GetPositions() const;
		
		const TManagedArray<float>& GetPointScales() const;

		const TManagedArray<float>& GetLengthFromRootsArray() const;

		virtual void CopyEntry(int32 FromIndex, int32 ToIndex) override;

		virtual void RemoveEntries(int32 NumEntries, int32 StartIndex) override;
		
		int32 AddElements(int NumElements);

		void FillPositions(const TArray<FVector3f>& InputArray);

		void FillLFR(const TArray<float>& InputArray);

		void FillPointScaleGradients(const TArray<float>& InputArray);
		
		void FillHullGradients(const TArray<float>& InputArray);
		
		void FillMainTrunkGradients(const TArray<float>& InputArray);
		
		void FillGroundGradients(const TArray<float>& InputArray);
		
		void FillPointScales(const TArray<float>& InputArray);

		void FillBudDirections(const TArray<TArray<FVector3f>>& InputArray);
		
		void FillBranchGradients(const TArray<float>& InputArray);
		
		void FillBudHormoneLevels(const TArray<TArray<float>>& InputArray);
		
		void FillPlantGradients(const TArray<float>& InputArray);
		
		void FillLengthFromSeeds(const TArray<float>& InputArray);
		
		void FillBudNumbers(const TArray<int32>& InputArray);
		
		void FillBudLightDetected(const TArray<TArray<float>>& InputArray);
		
		void FillBudDevelopment(const TArray<TArray<int>>& InputArray);

		void FillNjordPixelID(const TArray<float>& InputArray);

	private:
		TManagedArrayAccessor<FVector3f> Positions;
		TManagedArrayAccessor<float> LengthFromRoot;
		TManagedArrayAccessor<float> PointScaleGradient;
		TManagedArrayAccessor<float> HullGradient;
		TManagedArrayAccessor<float> MainTrunkGradient;
		TManagedArrayAccessor<float> GroundGradient;
		TManagedArrayAccessor<float> PointScale;
		TManagedArrayAccessor<TArray<FVector3f>> BudDirections;
		TManagedArrayAccessor<float> BranchGradients;
		TManagedArrayAccessor<TArray<float>> BudHormoneLevels;
		TManagedArrayAccessor<float> PlantGradients;
		TManagedArrayAccessor<float> LengthFromSeed;
		TManagedArrayAccessor<int32> BudNumber;
		TManagedArrayAccessor<float> NjordPixelIndex;
		TManagedArrayAccessor<TArray<float>> BudLightDetected;
		TManagedArrayAccessor<TArray<int>> BudDevelopment;
		TManagedArrayAccessor<float> TextureCoordV;
		TManagedArrayAccessor<float> TextureCoordUOffset;
		TManagedArrayAccessor<FVector2f> URange;
	};
}
