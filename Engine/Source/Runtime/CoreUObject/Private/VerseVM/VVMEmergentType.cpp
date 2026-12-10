// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMEmergentType.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMIntInline.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMShapeInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMAccessor.h"
#include "VerseVM/VVMAtomics.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMCreateFieldInlineCache.h"
#include "VerseVM/VVMLoadFieldInlineCache.h"
#include "VerseVM/VVMMap.h"
#include "VerseVM/VVMShape.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VEmergentType);

template <typename TVisitor>
void VEmergentType::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Shape, TEXT("Shape"));
	Visitor.Visit(Type, TEXT("Type"));
	Visitor.Visit(MeltTransition, TEXT("MeltTransition"));
	Visitor.Visit(CreatedFields, TEXT("CreatedFields"));
	Visitor.Visit(CachedFieldTransitions, TEXT("CachedFieldTransitions"));
	Visitor.Visit(CachedLoadFieldEntries, TEXT("CachedLoadFieldEntries"));
	Visitor.Visit(CachedCreateFieldEntries, TEXT("CachedCreateFieldEntries"));
}

bool VEmergentType::Equals(FAllocationContext Context, const VEmergentType& EmergentType, const VEmergentType* Other, const VBitMap* InCreatedFields)
{
	return EmergentType.Shape == Other->Shape && EmergentType.Type == Other->Type && EmergentType.CppClassInfo == Other->CppClassInfo && InCreatedFields->Equals(Context, Other->CreatedFields);
}

VEmergentType& VEmergentType::GetOrCreateMeltTransitionSlow(FAllocationContext Context)
{
	FCellUniqueLock Lock(Mutex);
	if (VEmergentType* Existing = MeltTransition.Get())
	{
		return *Existing;
	}

	VEmergentType* Transition = this;
	if (Shape->NumIndexedFields != Shape->GetNumFields())
	{
		// Only a type that is not already melted needs a new type to melt to.
		VShape& NewShape = Shape->CopyToMeltedShape(Context);
		V_DIE_UNLESS(NewShape.NumIndexedFields == NewShape.GetNumFields());

		Transition = VEmergentType::New(Context, &NewShape, Type.Get(), CppClassInfo);
		Transition->MeltTransition.Set(Context, Transition); // The MeltTransition of a MeltTransition is itself.
	}

	// All objects of this type must melt to one type, because emergent types are compared by pointer.
	// The lock makes this the only publication.
	TSAN_BEFORE(&MeltTransition);
	StoreStoreFence();
	MeltTransition.Set(Context, Transition);
	return *Transition;
}

VEmergentType::VEmergentType(FAllocationContext Context, VShape* InShape, VEmergentType* EmergentType, VType* InType, VCppClassInfo* InCppClassInfo)
	: VCell(Context, EmergentType)
	, Shape(Context, InShape)
	, Type(Context, InType)
	, CppClassInfo(InCppClassInfo)
{
	if (Shape && (Shape->NumIndexedFields || Shape->bHasAccessors))
	{
		CreatedFields.Init(Context, Shape->GetMaxFieldIndex());
	}
}

VEmergentType::VEmergentType(FAllocationContext Context, const VEmergentType* Other, const VBitMap* InCreatedFields)
	: VCell(Context, VEmergentTypeCreator::EmergentTypeForEmergentType.Get())
	, Shape(Context, Other->Shape.Get())
	, Type(Context, Other->Type.Get())
	, CppClassInfo(Other->CppClassInfo)
	, CreatedFields(Context, *InCreatedFields)
{
}

bool VEmergentType::IsFieldCreated(uint32 FieldIndex)
{
	return CreatedFields.CheckBit(FieldIndex);
}

template <typename CellType, typename MakeCellType>
CellType& VEmergentType::FindOrAddCachedCell(FAllocationContext Context, TWriteBarrier<VMap>& Cache, VValue Key, MakeCellType&& MakeCell)
{
	FCellUniqueLock Lock(Mutex);
	if (!Cache)
	{
		// init'd with size of 1 as my hunch is _most_ objects will be init'd in the same order each time and
		// thus will only ever have a single chain of emergent types they go through during initialization
		Cache.Set(Context, VMapBase::New<VMap>(Context, 1));
	}

	if (CellType* CachedCell = Cache->Find(Context, Key).DynamicCast<CellType>())
	{
		return *CachedCell;
	}

	CellType& NewCell = MakeCell();
	Cache->Add(Context, Key, NewCell);
	return NewCell;
}

VEmergentType* VEmergentType::MarkFieldAsCreated(FAllocationContext Context, uint32 FieldIndex)
{
	// Concurrent misses share one transition per field.
	return &FindOrAddCachedCell<VEmergentType>(Context, CachedFieldTransitions, VInt(Context, FieldIndex), [&]() -> VEmergentType& {
		VBitMap NewCreatedFields = VBitMap(Context, CreatedFields);
		NewCreatedFields.SetBit(Context, FieldIndex);
		return *VEmergentType::New(Context, this, &NewCreatedFields);
	});
}

VLoadFieldCacheEntry& VEmergentType::GetOrCreateLoadFieldCacheEntry(FAllocationContext Context, uint32 FieldIndex,
	const FLoadFieldCacheCase& CacheCase)
{
	V_DIE_UNLESS(CacheCase.EmergentTypeOffset == FHeap::EmergentTypePtrToOffset(this));

	// Use separate keys, because LoadField binds methods and LoadFieldForCall needs them unbound.
	const bool bForCall = CacheCase.Kind == FLoadFieldCacheCase::EKind::Method;
	const VInt Key(Context, FieldIndex * 2 + (bForCall ? 1 : 0));
	return FindOrAddCachedCell<VLoadFieldCacheEntry>(Context, CachedLoadFieldEntries, Key, [&]() -> VLoadFieldCacheEntry& {
		return VLoadFieldCacheEntry::New(Context, CacheCase);
	});
}

VCreateFieldCacheEntry& VEmergentType::GetOrCreateCreateFieldCacheEntry(FAllocationContext Context, VUniqueString& FieldName,
	const FCreateFieldCacheCase& CacheCase)
{
	return FindOrAddCachedCell<VCreateFieldCacheEntry>(Context, CachedCreateFieldEntries, VValue(FieldName), [&]() -> VCreateFieldCacheEntry& {
		return VCreateFieldCacheEntry::New(Context, FHeap::EmergentTypePtrToOffset(this), CacheCase);
	});
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
