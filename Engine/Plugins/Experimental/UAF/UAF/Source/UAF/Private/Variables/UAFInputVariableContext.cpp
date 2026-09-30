// Copyright Epic Games, Inc. All Rights Reserved.

#include "Variables/UAFInputVariableContext.h"

#include "Variables/UAFVariableTypeConversion.h"

#include "AnimNextRigVMAsset.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "Param/ParamType.h"

namespace UE::UAF
{

namespace Private
{

// Strict-type value copy into a property bag slot. Conversions are not supported
// here; external callers state the variable's exact type.
static EPropertyBagResult CopyValueToBagSlot(FInstancedPropertyBag& OutBag, int32 InVariableIndex, const FAnimNextParamType& InType, TConstArrayView<uint8> InNewValue)
{
	const UPropertyBag* PropertyBagStruct = OutBag.GetPropertyBagStruct();
	check(PropertyBagStruct != nullptr);
	const FPropertyBagPropertyDesc& Desc = PropertyBagStruct->GetPropertyDescs()[InVariableIndex];

	if (FAnimNextParamType::FromPropertyBagPropertyDesc(Desc) != InType)
	{
		return EPropertyBagResult::TypeMismatch;
	}

	uint8* DestMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(OutBag.GetMutableValue().GetMemory());
	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Desc.CachedProperty))
	{
		BoolProperty->SetPropertyValue(DestMemory, *reinterpret_cast<const bool*>(InNewValue.GetData()));
	}
	else
	{
		Desc.CachedProperty->CopyCompleteValue(DestMemory, InNewValue.GetData());
	}
	return EPropertyBagResult::Success;
}

// Strict-type value copy out of a property bag slot
static EPropertyBagResult CopyValueFromBagSlot(const FInstancedPropertyBag& InBag, int32 InVariableIndex, const FAnimNextParamType& InType, TArrayView<uint8> OutValue, const FProperty* InDestProperty)
{
	const UPropertyBag* PropertyBagStruct = InBag.GetPropertyBagStruct();
	check(PropertyBagStruct != nullptr);
	const FPropertyBagPropertyDesc& Desc = PropertyBagStruct->GetPropertyDescs()[InVariableIndex];

	const FAnimNextParamType StoredType = FAnimNextParamType::FromPropertyBagPropertyDesc(Desc);
	if (StoredType != InType)
	{
		// Converting-read parity with container storage: readers of Internal variables get
		// type conversion, so readers of Input variables must too
		const uint8* MismatchedSrcMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(InBag.GetValue().GetMemory());
		return GetVariableFromMismatchedType(Desc.CachedProperty, StoredType, InType, MismatchedSrcMemory, OutValue.GetData(), InDestProperty);
	}

	const uint8* SrcMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(InBag.GetValue().GetMemory());
	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Desc.CachedProperty))
	{
		*reinterpret_cast<bool*>(OutValue.GetData()) = BoolProperty->GetPropertyValue(SrcMemory);
	}
	else
	{
		Desc.CachedProperty->CopyCompleteValue(OutValue.GetData(), SrcMemory);
	}
	return EPropertyBagResult::Success;
}

// Returns a view over a bag slot's value memory after a strict type check
static EPropertyBagResult GetBagSlotView(const FInstancedPropertyBag& InBag, int32 InVariableIndex, const FAnimNextParamType& InType, TArrayView<uint8>& OutView)
{
	const UPropertyBag* PropertyBagStruct = InBag.GetPropertyBagStruct();
	check(PropertyBagStruct != nullptr);
	const FPropertyBagPropertyDesc& Desc = PropertyBagStruct->GetPropertyDescs()[InVariableIndex];

	if (FAnimNextParamType::FromPropertyBagPropertyDesc(Desc) != InType)
	{
		return EPropertyBagResult::TypeMismatch;
	}

	// The const_cast stays confined here; const callers wrap the view back to const
	uint8* Memory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(const_cast<FInstancedPropertyBag&>(InBag).GetMutableValue().GetMemory());
	OutView = TArrayView<uint8>(Memory, Desc.CachedProperty->GetElementSize());
	return EPropertyBagResult::Success;
}

// Finds the property index for a variable name in the provider's compiled Input bag
static int32 FindInputVariableIndex(const FInstancedPropertyBag& InBag, FName InName)
{
	const UPropertyBag* PropertyBagStruct = InBag.GetPropertyBagStruct();
	if (PropertyBagStruct == nullptr)
	{
		return INDEX_NONE;
	}

	TConstArrayView<FPropertyBagPropertyDesc> Descs = PropertyBagStruct->GetPropertyDescs();
	for (int32 DescIndex = 0; DescIndex < Descs.Num(); ++DescIndex)
	{
		if (Descs[DescIndex].Name == InName)
		{
			return DescIndex;
		}
	}
	return INDEX_NONE;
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
		if (Private::FindInputVariableIndex(ProviderAsset->GetInputVariableDefaults(), InVariable.GetName()) == INDEX_NONE)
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
		if (Private::FindInputVariableIndex(ProviderAsset->GetInputVariableDefaults(), InVariable.GetName()) == INDEX_NONE)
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
		VariableIndex = Private::FindInputVariableIndex(InputDefaults, InVariable.GetName());
		if (VariableIndex != INDEX_NONE)
		{
			SourceBag = &InputDefaults;
		}
	}

	if (SourceBag == nullptr || VariableIndex == INDEX_NONE)
	{
		return EPropertyBagResult::PropertyNotFound;
	}

	TArrayView<uint8> View;
	const EPropertyBagResult Result = Private::GetBagSlotView(*SourceBag, VariableIndex, InType, View);
	if (Result == EPropertyBagResult::TypeMismatch)
	{
		// Internal-variable reads convert compatible types, so Input reads convert too.
		// A stack temporary holds fixed-size value kinds without construction.
		if (InType.GetContainerType() == FAnimNextParamType::EContainerType::None)
		{
			switch (InType.GetValueType())
			{
			case EPropertyBagPropertyType::Bool:
			case EPropertyBagPropertyType::Byte:
			case EPropertyBagPropertyType::Int32:
			case EPropertyBagPropertyType::Int64:
			case EPropertyBagPropertyType::Float:
			case EPropertyBagPropertyType::Double:
			case EPropertyBagPropertyType::Name:
			case EPropertyBagPropertyType::Enum:
			{
				alignas(16) uint8 Converted[16] = { 0 };
				check(InType.GetValueTypeSize() <= sizeof(Converted));
				const FPropertyBagPropertyDesc& Desc = SourceBag->GetPropertyBagStruct()->GetPropertyDescs()[VariableIndex];
				const uint8* SrcMemory = Desc.CachedProperty->ContainerPtrToValuePtr<uint8>(SourceBag->GetValue().GetMemory());
				const EPropertyBagResult ConvertResult = Private::GetVariableFromMismatchedType(Desc.CachedProperty, FAnimNextParamType::FromPropertyBagPropertyDesc(Desc), InType, SrcMemory, Converted);
				if (ConvertResult != EPropertyBagResult::Success)
				{
					return ConvertResult;
				}
				InFunction(TConstArrayView<uint8>(Converted, InType.GetValueTypeSize()));
				return EPropertyBagResult::Success;
			}
			default:
				break;
			}
		}
		return Result;
	}
	if (Result != EPropertyBagResult::Success)
	{
		return Result;
	}

	InFunction(TConstArrayView<uint8>(View.GetData(), View.Num()));
	return EPropertyBagResult::Success;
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
	const int32 VariableIndex = Private::FindInputVariableIndex(InputDefaults, InVariable.GetName());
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
