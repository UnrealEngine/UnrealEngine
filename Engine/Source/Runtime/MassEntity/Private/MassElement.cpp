// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassElement.h"

DEFINE_TYPEBITSET(FMassExternalSubsystemBitSet);

namespace UE::Mass
{
	DEFINE_TYPEBITSET(FElementBitSetBase);

	TStaticArray<FElementBitSetBase, static_cast<uint8>(EElementType::MAX)> FElementBitSet::ElementTypeBitArrays;
	FElementBitSet FElementBitSet::AllSharedFragmentsBitSet;
	FElementBitSet FElementBitSet::AllFragmentsAndTagsBitSet;
	bool FElementBitSet::bTypeBitSetsDirty = false;
	FDelegateHandle FElementBitSet::OnTypeRegisteredDelegateHandle;
}
