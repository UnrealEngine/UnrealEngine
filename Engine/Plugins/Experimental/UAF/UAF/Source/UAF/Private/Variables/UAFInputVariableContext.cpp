// Copyright Epic Games, Inc. All Rights Reserved.

#include "Variables/UAFInputVariableContext.h"

#include "Variables/UAFVariableTypeConversion.h"
#include "Variables/UAFVariableBagUtils.h"

#include "AnimNextRigVMAsset.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "Param/ParamType.h"

namespace UE::UAF
{

namespace Private
{

// Copies a value into a property bag slot, converting compatible types like a read does.
static EPropertyBagResult CopyValueToBagSlot(FInstancedPropertyBag& OutBag, int32 InVariableIndex, const FAnimNextParamType& InType, TConstArrayView<uint8> InNewValue)
{
	const UPropertyBag* PropertyBagStruct = OutBag.GetPropertyBagStruct();
	check(PropertyBagStruct != nullptr);
	const FPropertyBagPropertyDesc& Desc = PropertyBagStruct->GetPropertyDescs()[InVariableIndex];

	uint8* DestMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(OutBag.GetMutableValue().GetMemory());
	return CopyVariableToProperty(InType, InNewValue, Desc.CachedProperty, DestMemory);
}

} // namespace Private

FUAFInputVariableProviderHandle::~FUAFInputVariableProviderHandle()
{
	if (TSharedPtr<FUAFInputVariableContext> Context = OwningContext.Pin())
	{
		Context->HandleReleased(Entry);
	}
}

uint8* FUAFInputVariableProviderHandle::GetLiveVariableMemory(FName InVariableName) const
{
	return Entry.IsValid() ? Entry->GetLiveVariableMemory(InVariableName) : nullptr;
}

TSharedRef<FUAFInputVariableContext> FUAFInputVariableContext::Create()
{
	return MakeShareable(new FUAFInputVariableContext());
}

FUAFInputVariableContext::~FUAFInputVariableContext() = default;

TSharedPtr<FUAFInputVariableProviderHandle> FUAFInputVariableContext::RegisterVariables(const UUAFRigVMAsset* InProviderAsset)
{
	if (InProviderAsset == nullptr)
	{
		return nullptr;
	}

	TUniqueLock ScopeLock(Lock);

	FEntryRecord* Record = FindOrCreateEntryRecord(InProviderAsset, /*bContextOwned*/false);
	Record->HandleCount++;

	TSharedPtr<FUAFInputVariableProviderHandle> Handle = MakeShareable(new FUAFInputVariableProviderHandle());
	Handle->OwningContext = AsWeak();
	Handle->Entry = Record->Entry;
	return Handle;
}

// Adopts a recompiled Input layout on a surviving entry. Pending writes fold into the
// live values first so they migrate too. All three bags then take the new layout;
// name-matching values persist and compatible types convert. Property bag structs are
// deduplicated globally, so pointer identity detects change.
void FUAFInputVariableContext::ReconcileEntryLayout(FUAFInputVariableProviderEntry& Entry)
{
	const FInstancedPropertyBag& CurrentDefaults = Entry.ProviderAsset->GetInputVariableDefaults();
	if (Entry.LiveValues.GetPropertyBagStruct() == CurrentDefaults.GetPropertyBagStruct())
	{
		return;
	}

	if (const UPropertyBag* OldBagStruct = Entry.LiveValues.GetPropertyBagStruct())
	{
		TConstArrayView<FPropertyBagPropertyDesc> OldDescs = OldBagStruct->GetPropertyDescs();
		for (int32 BufferIndex = 0; BufferIndex < 2; ++BufferIndex)
		{
			for (TConstSetBitIterator<> It(Entry.DirtyFlags[BufferIndex]); It; ++It)
			{
				const FPropertyBagPropertyDesc& Desc = OldDescs[It.GetIndex()];
				const uint8* SrcMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Entry.WriteBuffers[BufferIndex].GetValue().GetMemory());
				uint8* DestMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Entry.LiveValues.GetMutableValue().GetMemory());
				Desc.CachedProperty->CopyCompleteValue(DestMemory, SrcMemory);
			}
		}
	}

	// Migrate by name; bag migration matches by property ID, and recompiles do not
	// preserve IDs. Same-type values copy, compatible types convert, everything else
	// keeps the compiled default.
	FInstancedPropertyBag NewLive = CurrentDefaults;
	if (const UPropertyBag* OldBagStruct = Entry.LiveValues.GetPropertyBagStruct())
	{
		if (const UPropertyBag* NewBagStruct = NewLive.GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& NewDesc : NewBagStruct->GetPropertyDescs())
			{
				const FPropertyBagPropertyDesc* OldDesc = OldBagStruct->FindPropertyDescByName(NewDesc.Name);
				if (OldDesc == nullptr || OldDesc->CachedProperty == nullptr || NewDesc.CachedProperty == nullptr)
				{
					continue;
				}

				const uint8* SrcMemory = OldDesc->CachedProperty->ContainerPtrToValuePtr<uint8>(Entry.LiveValues.GetValue().GetMemory());
				uint8* DestMemory = NewDesc.CachedProperty->ContainerPtrToValuePtr<uint8>(NewLive.GetMutableValue().GetMemory());
				const FAnimNextParamType OldType = FAnimNextParamType::FromPropertyBagPropertyDesc(*OldDesc);
				const FAnimNextParamType NewType = FAnimNextParamType::FromPropertyBagPropertyDesc(NewDesc);
				if (OldType == NewType)
				{
					NewDesc.CachedProperty->CopyCompleteValue(DestMemory, SrcMemory);
				}
				else
				{
					Private::GetVariableFromMismatchedType(OldDesc->CachedProperty, OldType, NewType, SrcMemory, DestMemory, NewDesc.CachedProperty);
				}
			}
		}
	}
	Entry.LiveValues = MoveTemp(NewLive);
	Entry.WriteBuffers[0] = Entry.LiveValues;
	Entry.WriteBuffers[1] = Entry.LiveValues;
	Entry.WriteIndex = 0;

	Entry.NameToIndex.Reset();
	int32 NumProperties = 0;
	if (const UPropertyBag* NewBagStruct = Entry.LiveValues.GetPropertyBagStruct())
	{
		TConstArrayView<FPropertyBagPropertyDesc> Descs = NewBagStruct->GetPropertyDescs();
		NumProperties = Descs.Num();
		Entry.NameToIndex.Reserve(NumProperties);
		for (int32 DescIndex = 0; DescIndex < NumProperties; ++DescIndex)
		{
			Entry.NameToIndex.Add(Descs[DescIndex].Name, DescIndex);
		}
	}
	Entry.DirtyFlags[0].Init(false, NumProperties);
	Entry.DirtyFlags[1].Init(false, NumProperties);
	Entry.bAnyDirty[0] = false;
	Entry.bAnyDirty[1] = false;
}

FUAFInputVariableContext::FEntryRecord* FUAFInputVariableContext::FindOrCreateEntryRecord(const UUAFRigVMAsset* InProviderAsset, bool bContextOwned)
{
	if (FEntryRecord* ExistingRecord = Entries.Find(InProviderAsset))
	{
		if (ExistingRecord->Entry.IsValid())
		{
			ReconcileEntryLayout(*ExistingRecord->Entry);
		}
		return ExistingRecord;
	}

	TSharedPtr<FUAFInputVariableProviderEntry> Entry = MakeShared<FUAFInputVariableProviderEntry>();
	Entry->ProviderAsset = InProviderAsset;

	const FInstancedPropertyBag& InputDefaults = InProviderAsset->GetInputVariableDefaults();
	Entry->LiveValues = InputDefaults;
	Entry->WriteBuffers[0] = InputDefaults;
	Entry->WriteBuffers[1] = InputDefaults;

	if (const UPropertyBag* PropertyBagStruct = InputDefaults.GetPropertyBagStruct())
	{
		TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBagStruct->GetPropertyDescs();
		Entry->NameToIndex.Reserve(Descs.Num());
		for (int32 DescIndex = 0; DescIndex < Descs.Num(); ++DescIndex)
		{
			Entry->NameToIndex.Add(Descs[DescIndex].Name, DescIndex);
		}
		Entry->DirtyFlags[0].Init(false, Descs.Num());
		Entry->DirtyFlags[1].Init(false, Descs.Num());
	}

	FEntryRecord& NewRecord = Entries.Add(InProviderAsset);
	NewRecord.Entry = MoveTemp(Entry);
	NewRecord.bContextOwned = bContextOwned;

	return Entries.Find(InProviderAsset);
}

void FUAFInputVariableContext::HandleReleased(const TSharedPtr<FUAFInputVariableProviderEntry>& InEntry)
{
	if (!InEntry.IsValid())
	{
		return;
	}

	TUniqueLock ScopeLock(Lock);

	const TObjectKey<const UUAFRigVMAsset> Key(InEntry->ProviderAsset);
	FEntryRecord* Record = Entries.Find(Key);
	if (Record == nullptr || Record->Entry != InEntry)
	{
		return;
	}

	Record->HandleCount--;
	if (Record->HandleCount <= 0 && !Record->bContextOwned)
	{
		Entries.Remove(Key);
	}
}

const UUAFRigVMAsset* FUAFInputVariableContext::FindProviderByName(const FName InVariableName) const
{
	if (InVariableName.IsNone())
	{
		return nullptr;
	}

	TSharedLock ScopeLock(Lock);

	for (const TPair<TObjectKey<const UUAFRigVMAsset>, FEntryRecord>& Pair : Entries)
	{
		if (Pair.Value.Entry.IsValid() && Pair.Value.Entry->NameToIndex.Contains(InVariableName))
		{
			return Pair.Value.Entry->ProviderAsset;
		}
	}
	return nullptr;
}

EPropertyBagResult FUAFInputVariableContext::SetVariable(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TConstArrayView<uint8> InNewValue)
{
	const UUAFRigVMAsset* ProviderAsset = Cast<UUAFRigVMAsset>(InVariable.GetObject());
	if (ProviderAsset == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	TUniqueLock ScopeLock(Lock);

	FEntryRecord* Record = Entries.Find(ProviderAsset);
	if (Record == nullptr)
	{
		// Create the entry lazily on first external write, but only when the variable
		// exists in the provider's compiled Input bag
		if (Private::FindVariableIndex(ProviderAsset->GetInputVariableDefaults(), InVariable.GetName()) == INDEX_NONE)
		{
			return EPropertyBagResult::PropertyNotFound;
		}
		Record = FindOrCreateEntryRecord(ProviderAsset, /*bContextOwned*/true);
	}

	FUAFInputVariableProviderEntry& Entry = *Record->Entry;
	const int32* VariableIndex = Entry.NameToIndex.Find(InVariable.GetName());
	if (VariableIndex == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	const EPropertyBagResult Result = Private::CopyValueToBagSlot(Entry.WriteBuffers[Entry.WriteIndex], *VariableIndex, InType, InNewValue);
	if (Result == EPropertyBagResult::Success)
	{
		Entry.DirtyFlags[Entry.WriteIndex][*VariableIndex] = true;
		Entry.bAnyDirty[Entry.WriteIndex] = true;
	}
	return Result;
}

EPropertyBagResult FUAFInputVariableContext::WriteVariable(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TFunctionRef<void(TArrayView<uint8>)> InFunction)
{
	const UUAFRigVMAsset* ProviderAsset = Cast<UUAFRigVMAsset>(InVariable.GetObject());
	if (ProviderAsset == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	TUniqueLock ScopeLock(Lock);

	FEntryRecord* Record = Entries.Find(ProviderAsset);
	if (Record == nullptr)
	{
		if (Private::FindVariableIndex(ProviderAsset->GetInputVariableDefaults(), InVariable.GetName()) == INDEX_NONE)
		{
			return EPropertyBagResult::PropertyNotFound;
		}
		Record = FindOrCreateEntryRecord(ProviderAsset, /*bContextOwned*/true);
	}

	FUAFInputVariableProviderEntry& Entry = *Record->Entry;
	const int32* VariableIndex = Entry.NameToIndex.Find(InVariable.GetName());
	if (VariableIndex == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	// A partial in-place write must start from the current value, not a stale buffer
	if (!Entry.DirtyFlags[Entry.WriteIndex][*VariableIndex])
	{
		TArrayView<uint8> LiveView;
		if (Private::GetBagSlotView(Entry.LiveValues, *VariableIndex, InType, LiveView) == EPropertyBagResult::Success)
		{
			TArrayView<uint8> PendingView;
			Private::GetBagSlotView(Entry.WriteBuffers[Entry.WriteIndex], *VariableIndex, InType, PendingView);
			const FPropertyBagPropertyDesc& Desc = Entry.LiveValues.GetPropertyBagStruct()->GetPropertyDescs()[*VariableIndex];
			Desc.CachedProperty->CopyCompleteValue(PendingView.GetData(), LiveView.GetData());
		}
	}

	TArrayView<uint8> View;
	const EPropertyBagResult Result = Private::GetBagSlotView(Entry.WriteBuffers[Entry.WriteIndex], *VariableIndex, InType, View);
	if (Result != EPropertyBagResult::Success)
	{
		return Result;
	}

	InFunction(View);
	Entry.DirtyFlags[Entry.WriteIndex][*VariableIndex] = true;
	Entry.bAnyDirty[Entry.WriteIndex] = true;
	return EPropertyBagResult::Success;
}

EPropertyBagResult FUAFInputVariableContext::ReadVariable(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TFunctionRef<void(TConstArrayView<uint8>)> InFunction) const
{
	const UUAFRigVMAsset* ProviderAsset = Cast<UUAFRigVMAsset>(InVariable.GetObject());
	if (ProviderAsset == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	TSharedLock ScopeLock(Lock);

	const FInstancedPropertyBag* SourceBag = nullptr;
	int32 VariableIndex = INDEX_NONE;

	if (const FEntryRecord* Record = Entries.Find(ProviderAsset))
	{
		const FUAFInputVariableProviderEntry& Entry = *Record->Entry;
		if (const int32* FoundIndex = Entry.NameToIndex.Find(InVariable.GetName()))
		{
			VariableIndex = *FoundIndex;
			const bool bPendingWrite = Entry.DirtyFlags[Entry.WriteIndex].IsValidIndex(VariableIndex) && Entry.DirtyFlags[Entry.WriteIndex][VariableIndex];
			SourceBag = bPendingWrite ? &Entry.WriteBuffers[Entry.WriteIndex] : &Entry.LiveValues;
		}
	}
	else
	{
		const FInstancedPropertyBag& InputDefaults = ProviderAsset->GetInputVariableDefaults();
		VariableIndex = Private::FindVariableIndex(InputDefaults, InVariable.GetName());
		if (VariableIndex != INDEX_NONE)
		{
			SourceBag = &InputDefaults;
		}
	}

	if (SourceBag == nullptr || VariableIndex == INDEX_NONE)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	return Private::ReadValueFromBagSlot(*SourceBag, VariableIndex, InType, InFunction);
}

EPropertyBagResult FUAFInputVariableContext::ReadLiveVariable(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TArrayView<uint8> OutValue, const FProperty* InDestProperty) const
{
	const UUAFRigVMAsset* ProviderAsset = Cast<UUAFRigVMAsset>(InVariable.GetObject());
	if (ProviderAsset == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	TSharedLock ScopeLock(Lock);

	if (const FEntryRecord* Record = Entries.Find(ProviderAsset))
	{
		if (const int32* VariableIndex = Record->Entry->NameToIndex.Find(InVariable.GetName()))
		{
			return Private::CopyValueFromBagSlot(Record->Entry->LiveValues, *VariableIndex, InType, OutValue, InDestProperty);
		}
		return EPropertyBagResult::PropertyNotFound;
	}

	// No entry means nobody has written this provider's inputs: the value is the
	// asset's compiled default
	const FInstancedPropertyBag& InputDefaults = ProviderAsset->GetInputVariableDefaults();
	const int32 VariableIndex = Private::FindVariableIndex(InputDefaults, InVariable.GetName());
	if (VariableIndex == INDEX_NONE)
	{
		return EPropertyBagResult::PropertyNotFound;
	}
	return Private::CopyValueFromBagSlot(InputDefaults, VariableIndex, InType, OutValue, InDestProperty);
}

void FUAFInputVariableContext::FlushDirtyInputs()
{
	TUniqueLock ScopeLock(Lock);

	for (TPair<TObjectKey<const UUAFRigVMAsset>, FEntryRecord>& Pair : Entries)
	{
		FUAFInputVariableProviderEntry& Entry = *Pair.Value.Entry;

		const int32 FlushIndex = Entry.WriteIndex;
		if (!Entry.bAnyDirty[FlushIndex])
		{
			continue;
		}

		// Flip so subsequent external writes target the other buffer
		Entry.WriteIndex = 1 - Entry.WriteIndex;

		const UPropertyBag* PropertyBagStruct = Entry.LiveValues.GetPropertyBagStruct();
		check(PropertyBagStruct != nullptr);
		TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBagStruct->GetPropertyDescs();

		for (TConstSetBitIterator<> It(Entry.DirtyFlags[FlushIndex]); It; ++It)
		{
			const FPropertyBagPropertyDesc& Desc = Descs[It.GetIndex()];
			const uint8* SrcMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Entry.WriteBuffers[FlushIndex].GetValue().GetMemory());
			uint8* DestMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(Entry.LiveValues.GetMutableValue().GetMemory());
			Desc.CachedProperty->CopyCompleteValue(DestMemory, SrcMemory);
		}

		Entry.DirtyFlags[FlushIndex].Init(false, Descs.Num());
		Entry.bAnyDirty[FlushIndex] = false;
	}
}

#if UAF_VARIABLE_OVERRIDES_ENABLED
EPropertyBagResult FUAFInputVariableContext::DebugOverrideVariable(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TConstArrayView<uint8> InNewValue)
{
	const UUAFRigVMAsset* ProviderAsset = Cast<UUAFRigVMAsset>(InVariable.GetObject());
	if (ProviderAsset == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	TUniqueLock ScopeLock(Lock);

	FEntryRecord* Record = Entries.Find(ProviderAsset);
	if (Record == nullptr || !Record->Entry.IsValid())
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	FUAFInputVariableProviderEntry& Entry = *Record->Entry;
	const int32* VariableIndex = Entry.NameToIndex.Find(InVariable.GetName());
	if (VariableIndex == nullptr)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	// Deliberately leaves the write buffers and dirty flags alone. A pending external write still flushes on its own schedule and momentarily wins
	// The caller re-stomps every tick, so the override is what evaluation sees.
	return Private::CopyValueToBagSlot(Entry.LiveValues, *VariableIndex, InType, InNewValue);
}

void FUAFInputVariableContext::DebugForEachVariable(TFunctionRef<void(const FAnimNextVariableReference&, const FAnimNextParamType&)> InFunction) const
{
	TSharedLock ScopeLock(Lock);

	for (const TPair<TObjectKey<const UUAFRigVMAsset>, FEntryRecord>& Pair : Entries)
	{
		const TSharedPtr<FUAFInputVariableProviderEntry>& Entry = Pair.Value.Entry;
		if (!Entry.IsValid() || Entry->ProviderAsset == nullptr)
		{
			continue;
		}

		const UPropertyBag* BagStruct = Entry->LiveValues.GetPropertyBagStruct();
		if (BagStruct == nullptr)
		{
			continue;
		}

		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			InFunction(FAnimNextVariableReference::FromName(Desc.Name, Entry->ProviderAsset), FAnimNextParamType::FromPropertyBagPropertyDesc(Desc));
		}
	}
}
#endif // UAF_VARIABLE_OVERRIDES_ENABLED

void FUAFInputVariableContext::AddReferencedObjects(FReferenceCollector& Collector)
{
	TUniqueLock ScopeLock(Lock);

	// Root each live provider entry's UObjects. A consuming entry holds a registration
	// handle for its lifetime, so any entry a reader can reach is still in the map.
	for (const TPair<TObjectKey<const UUAFRigVMAsset>, FEntryRecord>& Pair : Entries)
	{
		const TSharedPtr<FUAFInputVariableProviderEntry>& Entry = Pair.Value.Entry;
		if (!Entry.IsValid())
		{
			continue;
		}
		Collector.AddReferencedObject(Entry->ProviderAsset);
		Collector.AddPropertyReferencesWithStructARO(FInstancedPropertyBag::StaticStruct(), &Entry->LiveValues);
		Collector.AddPropertyReferencesWithStructARO(FInstancedPropertyBag::StaticStruct(), &Entry->WriteBuffers[0]);
		Collector.AddPropertyReferencesWithStructARO(FInstancedPropertyBag::StaticStruct(), &Entry->WriteBuffers[1]);
	}
}

FString FUAFInputVariableContext::GetReferencerName() const
{
	return TEXT("FUAFInputVariableContext");
}

} // namespace UE::UAF
