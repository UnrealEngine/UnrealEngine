// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/VerseValuePropertyReferences.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM.h"
#include "Containers/Set.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/VerseValueProperty.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMCppClassInfo.h"

namespace
{
class FVerseValueObjectReferenceArchive : public FArchiveUObject
{
public:
	explicit FVerseValueObjectReferenceArchive(TFunctionRef<void(const UObject*)> InObjectFunc)
		: ObjectFunc(InObjectFunc)
	{
		ArIsObjectReferenceCollector = true;
		ArShouldSkipBulkData = true;
	}

	virtual FArchive& operator<<(UObject*& Object) override
	{
		if (Object)
		{
			ObjectFunc(Object);
		}
		return *this;
	}

	virtual FArchive& operator<<(Verse::VCell*& Cell) override
	{
		AutoRTFM::UnreachableIfClosed();

		if (Cell && Cell->GetCppClassInfo()->InstancedCell)
		{
			bool bAlreadyVisited = false;
			VisitedCells.Add(Cell, &bAlreadyVisited);
			if (!bAlreadyVisited)
			{
				Verse::FAllocationContext Context = Verse::FAllocationContextPromise{};
				Cell->Serialize(Context, *this);
			}
		}
		return *this;
	}

private:
	TFunctionRef<void(const UObject*)> ObjectFunc;
	TSet<Verse::VCell*> VisitedCells;
};
}

void UE::Private::ForEachObjectReferencedByVerseValue(const FVRestValueProperty& Property, const void* ValueAddress, TFunctionRef<void(const UObject*)> ObjectFunc)
{
	FVerseValueObjectReferenceArchive Archive(ObjectFunc);
	FStructuredArchiveFromArchive StructuredArchive(Archive);
	Property.SerializeItem(StructuredArchive.GetSlot(), const_cast<void*>(ValueAddress), nullptr);
}

#endif // WITH_VERSE_VM
