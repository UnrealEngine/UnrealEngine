// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassElement.h"

DEFINE_TYPEBITSET(FMassExternalSubsystemBitSet);

namespace UE::Mass
{
	DEFINE_TYPEBITSET(FElementBitSetBase);

	TStaticArray<FElementBitSetBase, static_cast<uint8>(EElementType::MAX)> FElementBitSet::ElementTypeBitArrays;
	FElementBitSet FElementBitSet::AllSharedFragmentsBitSet;
	FElementBitSet FElementBitSet::AllFragmentsAndTagsBitSet;
	FElementBitSet FElementBitSet::AllSparseElementsBitSet;
	FDelegateHandle FElementBitSet::OnTypeRegisteredDelegateHandle;

	void FElementBitSet::OnTypeRegistered(const TNotNull<const UStruct*> Type, int32 Index)
	{
		const EElementType ElementType = DetermineElementType(Type);
		GetTypeBitArray(ElementType).AddAtIndex(Index);

		switch (ElementType)
		{
		case EElementType::Fragment: [[fallthrough]];
		case EElementType::Tag:
			AllFragmentsAndTagsBitSet.AddAtIndex(Index);
			if (IsSparse(Type))
			{
				AllSparseElementsBitSet.AddAtIndex(Index);
			}
			break;
		case EElementType::ChunkFragment:
			break;
		case EElementType::SharedFragment: [[fallthrough]];
		case EElementType::ConstSharedFragment:
			AllSharedFragmentsBitSet.AddAtIndex(Index);
			break;
		}
	}
} // namespace UE::Mass
