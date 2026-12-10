// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMNamedType.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMTupleType.h"

namespace Verse
{

template <typename FunctorType> // FunctorType is (VTupleType*) -> void
void VPackage::ForEachUsedTupleType(FAccessContext Context, FunctorType&& F)
{
	FCellUniqueLock Lock(Mutex);
	for (VTupleType* Element : WeakUsedTupleTypes)
	{
		if (VCell* TupleType = Context.RunWeakReadBarrier(Element))
		{
			F(static_cast<VTupleType*>(TupleType));
		}
	}
}

template <typename FunctorType> // FunctorType is (VNamedType*) -> void
void VPackage::ForEachUsedImport(FunctorType&& F)
{
	if (UsedImports)
	{
		for (uint32 Index = 0; Index < UsedImports->Num(); ++Index)
		{
			F(&UsedImports->GetValue(Index).StaticCast<VNamedType>());
		}
	}
}

} // namespace Verse
#endif // WITH_VERSE_VM
