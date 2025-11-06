// Copyright Epic Games, Inc. All Rights Reserved.

#include "Facades/PVFoliageFacade.h"

#include "ProceduralVegetationModule.h"
#include "VisualizeTexture.h"
#include "Chaos/Deformable/MuscleActivationConstraints.h"
#include "Facades/PVAttributesNames.h"

namespace PV::Facades
{
	FFoliageFacade::FFoliageFacade(FManagedArrayCollection& InCollection, int32 InitialSize)
		: ConstCollection(InCollection)
		, Collection(&InCollection)
		, NamesAttribute(InCollection, AttributeNames::FoliageName, GroupNames::FoliageNamesGroup)
		, NameIdsAttribute(InCollection, AttributeNames::FoliageNameID, GroupNames::FoliageGroup)
		, BranchIdsAttribute(InCollection, AttributeNames::FoliageBranchID, GroupNames::FoliageGroup)
		, PivotPointsAttribute(InCollection, AttributeNames::FoliagePivotPoint, GroupNames::FoliageGroup)
		, UpVectorsAttribute(InCollection, AttributeNames::FoliageUPVector, GroupNames::FoliageGroup)
		, NormalVectorsAttribute(InCollection, AttributeNames::FoliageNormalVector, GroupNames::FoliageGroup)
		, ScalesAttribute(InCollection, AttributeNames::FoliageScale, GroupNames::FoliageGroup)
		, LengthFromRootAttribute(InCollection, AttributeNames::FoliageLengthFromRoot, GroupNames::FoliageGroup)
		, ParentBoneIdsAttribute(InCollection, AttributeNames::FoliageParentBoneID, GroupNames::FoliageGroup)
		, FoliageIdsAttribute(InCollection, AttributeNames::BranchFoliageIDs, GroupNames::BranchGroup)
		, FoliagePathAttribute(InCollection, AttributeNames::FoliagePath, GroupNames::DetailsGroup)
	{
		DefineSchema(InitialSize);
	}

	FFoliageFacade::FFoliageFacade(const FManagedArrayCollection& InCollection)
		: ConstCollection(InCollection)
		, Collection(nullptr)
		, NamesAttribute(InCollection, AttributeNames::FoliageName, GroupNames::FoliageNamesGroup)
		, NameIdsAttribute(InCollection, AttributeNames::FoliageNameID, GroupNames::FoliageGroup)
		, BranchIdsAttribute(InCollection, AttributeNames::FoliageBranchID, GroupNames::FoliageGroup)
		, PivotPointsAttribute(InCollection, AttributeNames::FoliagePivotPoint, GroupNames::FoliageGroup)
		, UpVectorsAttribute(InCollection, AttributeNames::FoliageUPVector, GroupNames::FoliageGroup)
		, NormalVectorsAttribute(InCollection, AttributeNames::FoliageNormalVector, GroupNames::FoliageGroup)
		, ScalesAttribute(InCollection, AttributeNames::FoliageScale, GroupNames::FoliageGroup)
		, LengthFromRootAttribute(InCollection, AttributeNames::FoliageLengthFromRoot, GroupNames::FoliageGroup)
		, ParentBoneIdsAttribute(InCollection, AttributeNames::FoliageParentBoneID, GroupNames::FoliageGroup)
		, FoliageIdsAttribute(InCollection, AttributeNames::BranchFoliageIDs, GroupNames::BranchGroup)
		, FoliagePathAttribute(InCollection, AttributeNames::FoliagePath, GroupNames::DetailsGroup)
	{
	}

	void FFoliageFacade::DefineSchema(int32 InitialSize)
	{
		check(!IsConst());

		if (!Collection->HasGroup(GroupNames::FoliageGroup))
		{
			Collection->AddGroup(GroupNames::FoliageGroup);
			if (InitialSize > 0)
			{
				Collection->AddElements(InitialSize, GroupNames::FoliageGroup);
			}
		}

		if (!Collection->HasGroup(GroupNames::FoliageNamesGroup))
		{
			Collection->AddGroup(GroupNames::FoliageNamesGroup);
		}

		if (!Collection->HasGroup(GroupNames::DetailsGroup))
		{
			Collection->AddGroup(GroupNames::DetailsGroup);
		}

		NamesAttribute.Add();
		NameIdsAttribute.Add();
		BranchIdsAttribute.Add();
		PivotPointsAttribute.Add();
		UpVectorsAttribute.Add();
		NormalVectorsAttribute.Add();
		ScalesAttribute.Add();
		LengthFromRootAttribute.Add();
		ParentBoneIdsAttribute.Add();
		FoliageIdsAttribute.Add();
		FoliagePathAttribute.Add();
	}

	bool FFoliageFacade::IsValid() const
	{
		return NamesAttribute.IsValid() && NameIdsAttribute.IsValid() && BranchIdsAttribute.IsValid() && PivotPointsAttribute.IsValid() &&
			UpVectorsAttribute.IsValid() && NormalVectorsAttribute.IsValid() && ScalesAttribute.IsValid() && LengthFromRootAttribute.IsValid() &&
			FoliageIdsAttribute.IsValid() && ParentBoneIdsAttribute.IsValid();
	}

	FFoliageEntryData FFoliageFacade::GetFoliageEntry(int32 Index) const
	{
		FFoliageEntryData ReturnData = {};
		if (IsValid() && Index > -1)
		{
			if (NameIdsAttribute.IsValidIndex(Index))
			{
				ReturnData.NameId = NameIdsAttribute.Get()[Index];
			}
			if (BranchIdsAttribute.IsValidIndex(Index))
			{
				ReturnData.BranchId = BranchIdsAttribute.Get()[Index];
			}
			if (PivotPointsAttribute.IsValidIndex(Index))
			{
				ReturnData.PivotPoint = PivotPointsAttribute.Get()[Index];
			}
			if (UpVectorsAttribute.IsValidIndex(Index))
			{
				ReturnData.UpVector = UpVectorsAttribute.Get()[Index];
			}
			if (NormalVectorsAttribute.IsValidIndex(Index))
			{
				ReturnData.NormalVector = NormalVectorsAttribute.Get()[Index];
			}
			if (ScalesAttribute.IsValidIndex(Index))
			{
				ReturnData.Scale = ScalesAttribute.Get()[Index];
			}
			if (LengthFromRootAttribute.IsValidIndex(Index))
			{
				ReturnData.LengthFromRoot = LengthFromRootAttribute.Get()[Index];
			}
			if (ParentBoneIdsAttribute.IsValidIndex(Index))
			{
				ReturnData.ParentBoneID = ParentBoneIdsAttribute.Get()[Index];
			}
		}
		return ReturnData;
	}

	float FFoliageFacade::GetLengthFromRoot(int32 Index) const
	{
		if (LengthFromRootAttribute.IsValid() && LengthFromRootAttribute.IsValidIndex(Index))
		{
			return LengthFromRootAttribute[Index];
		}

		static constexpr float DefaultLengthFromRoot = 0.0;
		return DefaultLengthFromRoot;
	}

	void FFoliageFacade::SetLengthFromRoot(int32 Index, float Input)
	{
		check(!IsConst());
		if (IsValid() && LengthFromRootAttribute.IsValidIndex(Index))
		{
			LengthFromRootAttribute.ModifyAt(Index, Input);
		}
	}

	int32 FFoliageFacade::GetParentBoneID(int32 Index) const
	{
		if (ParentBoneIdsAttribute.IsValid() && ParentBoneIdsAttribute.IsValidIndex(Index))
		{
			return ParentBoneIdsAttribute[Index];
		}

		return INDEX_NONE;
	}

	void FFoliageFacade::SetParentBoneID(int32 Index, int32 Input)
	{
		check(!IsConst());
		if (IsValid() && ParentBoneIdsAttribute.IsValidIndex(Index))
		{
			ParentBoneIdsAttribute.ModifyAt(Index, Input);
		}
	}

	const TArray<int32>& FFoliageFacade::GetFoliageEntryIdsForBranch(int32 Index) const
	{
		if (FoliageIdsAttribute.IsValid() && FoliageIdsAttribute.IsValidIndex(Index))
		{
			return FoliageIdsAttribute[Index];
		}

		static const TArray<int32> EmptyArray;
		return EmptyArray;
	}

	int32 FFoliageFacade::AddFoliageEntry(const FFoliageEntryData& InputData)
	{
		check(!IsConst());
		if (IsValid())
		{
			const int32 NewIndex = NameIdsAttribute.AddElements(1);
			NameIdsAttribute.Modify()[NewIndex] = InputData.NameId;
			BranchIdsAttribute.Modify()[NewIndex] = InputData.BranchId;
			PivotPointsAttribute.Modify()[NewIndex] = InputData.PivotPoint;
			UpVectorsAttribute.Modify()[NewIndex] = InputData.UpVector;
			NormalVectorsAttribute.Modify()[NewIndex] = InputData.NormalVector;
			ScalesAttribute.Modify()[NewIndex] = InputData.Scale;
			LengthFromRootAttribute.Modify()[NewIndex] = InputData.LengthFromRoot;
			ParentBoneIdsAttribute.Modify()[NewIndex] = InputData.ParentBoneID;

			return NewIndex;
		}
		return INDEX_NONE;
	}

	void FFoliageFacade::SetFoliageEntry(int32 Index, const FFoliageEntryData& InputData)
	{
		check(!IsConst());
		if (IsValid() && Index >= 0)
		{
			NameIdsAttribute.ModifyAt(Index, InputData.NameId);
			BranchIdsAttribute.ModifyAt(Index, InputData.BranchId);
			PivotPointsAttribute.ModifyAt(Index, InputData.PivotPoint);
			UpVectorsAttribute.ModifyAt(Index, InputData.UpVector);
			NormalVectorsAttribute.ModifyAt(Index, InputData.NormalVector);
			ScalesAttribute.ModifyAt(Index, InputData.Scale);
			LengthFromRootAttribute.ModifyAt(Index, InputData.LengthFromRoot);
			LengthFromRootAttribute.ModifyAt(Index, InputData.LengthFromRoot);
			LengthFromRootAttribute.ModifyAt(Index, InputData.LengthFromRoot);
			ParentBoneIdsAttribute.ModifyAt(Index, InputData.ParentBoneID);
		}
	}

	void FFoliageFacade::SetFoliageIdsArray(int32 Index, TArray<int32> InputIds)
	{
		check(!IsConst());
		if (IsValid() && FoliageIdsAttribute.IsValidIndex(Index))
		{
			FoliageIdsAttribute.Modify()[Index] = MoveTemp(InputIds);
		}
	}

	int32 FFoliageFacade::GetFoliageBranchId(int32 Index) const
	{
		if (BranchIdsAttribute.IsValid() && BranchIdsAttribute.IsValidIndex(Index))
		{
			return BranchIdsAttribute[Index];
		}
		return INDEX_NONE;
	}

	void FFoliageFacade::SetFoliageBranchId(int32 Index, int32 InputId)
	{
		check(!IsConst());
		if (IsValid() && BranchIdsAttribute.IsValidIndex(Index))
		{
			BranchIdsAttribute.ModifyAt(Index, InputId);
		}
	}

	const FString& FFoliageFacade::GetFoliageName(int32 Index) const
	{
		if (NamesAttribute.IsValid() && NamesAttribute.IsValidIndex(Index))
		{
			return NamesAttribute[Index];
		}

		const static FString DefaultFoliageName = FString();
		return DefaultFoliageName;
	}

	const TArray<FString>& FFoliageFacade::GetFoliageNames() const
	{
		if (NamesAttribute.IsValid())
		{
			return NamesAttribute.Get().GetConstArray();
		}

		const static TArray<FString> DefaultFoliageNames;
		return DefaultFoliageNames;
	}

	const FVector3f& FFoliageFacade::GetPivotPoint(int32 Index) const
	{
		if (PivotPointsAttribute.IsValid() && PivotPointsAttribute.IsValidIndex(Index))
		{
			return PivotPointsAttribute[Index];
		}

		static const FVector3f DefaultPivotPoint = FVector3f::Zero();
		return DefaultPivotPoint;
	}

	const FVector3f& FFoliageFacade::GetUpVector(const int32 Index) const
	{
		if (UpVectorsAttribute.IsValid() && UpVectorsAttribute.IsValidIndex(Index))
		{
			return UpVectorsAttribute[Index];
		}

		static const FVector3f DefaultUpVector = FVector3f::Zero();
		return DefaultUpVector;
	}

	const FVector3f& FFoliageFacade::GetNormalVector(const int32 Index) const
	{
		if (NormalVectorsAttribute.IsValid() && NormalVectorsAttribute.IsValidIndex(Index))
		{
			return NormalVectorsAttribute[Index];
		}

		static const FVector3f DefaultNormalVector = FVector3f::Zero();
		return DefaultNormalVector;
	}

	void FFoliageFacade::SetPivotPoint(const int32 Index, const FVector3f& Input)
	{
		check(!IsConst());
		if (IsValid() && PivotPointsAttribute.IsValidIndex(Index))
		{
			PivotPointsAttribute.ModifyAt(Index, Input);
		}
	}

	void FFoliageFacade::SetUpVector(int32 Index, const FVector3f& Input)
	{
		check(!IsConst());
		if (IsValid() && UpVectorsAttribute.IsValidIndex(Index))
		{
			UpVectorsAttribute.ModifyAt(Index, Input);
		}
	}

	void FFoliageFacade::SetNormalVector(int32 Index, const FVector3f& Input)
	{
		check(!IsConst());
		if (IsValid() && NormalVectorsAttribute.IsValidIndex(Index))
		{
			NormalVectorsAttribute.ModifyAt(Index, Input);
		}
	}

	void FFoliageFacade::SetScale(int32 Index, float Input)
	{
		check(!IsConst());
		if (IsValid() && ScalesAttribute.IsValidIndex(Index))
		{
			ScalesAttribute.ModifyAt(Index, Input);
		}
	}

	void FFoliageFacade::SetFoliageName(int32 Index, const FString& Input)
	{
		check(!IsConst());
		if (IsValid() && NamesAttribute.IsValidIndex(Index))
		{
			NamesAttribute.ModifyAt(Index, Input);
		}
	}

	void FFoliageFacade::SetFoliageNames(const TArray<FString>& InputNames)
	{
		check(!IsConst());
		Collection->EmptyGroup(GroupNames::FoliageNamesGroup);
		Collection->AddElements(InputNames.Num(), GroupNames::FoliageNamesGroup);
		for (int32 Index = 0; Index < InputNames.Num(); ++Index)
		{
			NamesAttribute.Modify()[Index] = InputNames[Index];
		}
	}

	void FFoliageFacade::SetFoliagePath(FString InPath)
	{
		check(!IsConst());

		const int32 NumElements = Collection->NumElements(GroupNames::DetailsGroup);

		if (NumElements == 0)
		{
			Collection->AddElements(1, GroupNames::DetailsGroup);
		}

		FoliagePathAttribute.Modify()[0] = MoveTemp(InPath);
	}

	FString FFoliageFacade::GetFoliagePath() const
	{
		if (FoliagePathAttribute.IsValid() && FoliagePathAttribute.IsValidIndex(0))
		{
			return FoliagePathAttribute[0];
		}

		return FString();
	}

	int32 FFoliageFacade::GetElementCount() const
	{
		return NameIdsAttribute.Num();
	}

	void FFoliageFacade::CopyEntry(int32 FromIndex, int32 ToIndex)
	{
		if (IsValid() && NameIdsAttribute.IsValidIndex(FromIndex) && NameIdsAttribute.IsValidIndex(ToIndex))
		{
			NameIdsAttribute.ModifyAt(ToIndex, NameIdsAttribute[FromIndex]);
			BranchIdsAttribute.ModifyAt(ToIndex, BranchIdsAttribute[FromIndex]);
			PivotPointsAttribute.ModifyAt(ToIndex, PivotPointsAttribute[FromIndex]);
			UpVectorsAttribute.ModifyAt(ToIndex, UpVectorsAttribute[FromIndex]);
			NormalVectorsAttribute.ModifyAt(ToIndex, NormalVectorsAttribute[FromIndex]);
			ScalesAttribute.ModifyAt(ToIndex, ScalesAttribute[FromIndex]);
			LengthFromRootAttribute.ModifyAt(ToIndex, LengthFromRootAttribute[FromIndex]);
			ParentBoneIdsAttribute.ModifyAt(ToIndex, ParentBoneIdsAttribute[FromIndex]);
		}
	}

	void FFoliageFacade::RemoveEntries(int32 NumEntries, int32 StartIndex)
	{
		if (IsValid() && NameIdsAttribute.IsValidIndex(StartIndex) && StartIndex + NumEntries <= NameIdsAttribute.Num())
		{
			NameIdsAttribute.RemoveElements(NumEntries, StartIndex);
		}
	}

	FTransform FFoliageFacade::GetFoliageTransform(int32 Id) const
	{
		const FFoliageEntryData Data = GetFoliageEntry(Id);

		const FVector UpVectorN = FVector(Data.UpVector).GetSafeNormal();
		if (UpVectorN.IsNearlyZero())
		{
			return FTransform(FQuat::Identity, FVector(Data.PivotPoint), FVector(Data.Scale));
		}

		const FVector NormalVectorN = FVector(Data.NormalVector).GetSafeNormal();

		FVector OrthogonalizedNormalVectorN =
			(NormalVectorN - FVector::DotProduct(NormalVectorN, UpVectorN) * UpVectorN).GetSafeNormal();
		if (OrthogonalizedNormalVectorN.IsNearlyZero())
		{
			FVector TempVector;
			UpVectorN.FindBestAxisVectors(TempVector, OrthogonalizedNormalVectorN);
		}

		const FQuat RotationQuat = FQuat(FRotationMatrix::MakeFromYZ(OrthogonalizedNormalVectorN, UpVectorN));
		return FTransform(RotationQuat, FVector(Data.PivotPoint), FVector(Data.Scale));
	}

	const TManagedArray<FVector3f>& FFoliageFacade::GetPivotPositions() const
	{
		return PivotPointsAttribute.Get();
	}

	TManagedArray<FVector3f>& FFoliageFacade::ModifyPivotPositions()
	{
		return PivotPointsAttribute.Modify();
	}
}
