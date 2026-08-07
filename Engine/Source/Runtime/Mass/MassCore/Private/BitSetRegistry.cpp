// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/BitSetRegistry.h"

namespace UE::Mass
{
	template<>
	FStructTracker& FFragmentBitRegistry::GetStructTracker()
	{
		// One tracker per domain, for the lifetime of the process. The single-tracker guarantee is what makes
		// the builder's cached GetTypeIndex<T>() correct.
		static FBitSetStructTracker Tracker(FMassFragment::StaticStruct()
			, [](const UStruct* Struct)
				{
					return UE::Mass::IsA<FMassFragment>(Struct);
				});
		return Tracker;
	}

	template<>
	FStructTracker& FTagBitRegistry::GetStructTracker()
	{
		static FBitSetStructTracker Tracker(FMassTag::StaticStruct()
			, [](const UStruct* Struct)
				{
					return UE::Mass::IsA<FMassTag>(Struct);
				});
		return Tracker;
	}
} // namespace UE::Mass
