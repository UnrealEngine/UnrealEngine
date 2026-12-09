// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMTransaction.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMFailureContext.h"
#include "VerseVM/VVMFrame.h"

namespace Verse
{

void FTransactionLogEntry::Backtrack(FAccessContext Context)
{
	switch (Type)
	{
		case EType::VValue:
			reinterpret_cast<TWriteBarrier<VValue>*>(Ptr)->Set(Context, VValue::Decode(OldValue));
			break;
		case EType::Aux:
			reinterpret_cast<TWriteBarrier<TAux<void>>*>(Ptr)->Set(Context, TAux<void>(BitCast<void*>(OldValue)));
			break;
		case EType::Cell:
			reinterpret_cast<TWriteBarrier<VCell>*>(Ptr)->Set(Context, BitCast<VCell*>(OldValue));
			break;
		case EType::Frame:
			reinterpret_cast<VFramePtr*>(Ptr)->Set(Context, BitCast<VFrame*>(OldValue));
			break;
		case EType::Raw1:
			std::memcpy(Ptr, &OldValue, 1);
			break;
		case EType::Raw2:
			std::memcpy(Ptr, &OldValue, 2);
			break;
		case EType::Raw4:
			std::memcpy(Ptr, &OldValue, 4);
			break;
		case EType::Raw8:
			std::memcpy(Ptr, &OldValue, 8);
			break;
		default:
			V_DIE("Unknown FTransactionLogEntry::EType encountered!");
			break;
	}
}

FTransactionLog::FAbortEntry::~FAbortEntry()
{
	if (Kind == EKind::Callback)
	{
		Callback.~TFunction<void()>();
	}
	else if (SavedProperty.SavedData)
	{
		if (!SavedProperty.Property->HasAnyPropertyFlags(CPF_IsPlainOldData | CPF_NoDestructor))
		{
			SavedProperty.Property->DestroyValue(SavedProperty.SavedData);
		}
		FMemory::Free(SavedProperty.SavedData);
	}
}

void FTransactionLog::AddProperty(FAccessContext Context, const FProperty* Property, void* Address)
{
	bool bAlreadySaved = false;
	SavedProperties.Add(Address, &bAlreadySaved);
	if (bAlreadySaved)
	{
		return;
	}

	const int32 Size = Property->GetSize();
	const int32 Alignment = Property->GetMinAlignment();
	void* SavedData = nullptr;
	if (Property->HasAllPropertyFlags(CPF_IsPlainOldData))
	{
		SavedData = FMemory::Malloc(Size, Alignment);
		FMemory::Memcpy(SavedData, Address, Size);
	}
	else
	{
		SavedData = FMemory::MallocZeroed(Size, Alignment);
		if (!Property->HasAnyPropertyFlags(CPF_ZeroConstructor))
		{
			Property->InitializeValue(SavedData);
		}
		Property->CopyCompleteValue(SavedData, Address);
	}

	OnAbort.Emplace(Property, Address, SavedData);
}

void FTransactionLog::Commit(FRunningContext Context, FTransaction* Parent)
{
	if (Parent)
	{
		if (!Parent->Log)
		{
			Parent->Log = this;
			return;
		}

		if (!IsEmpty())
		{
			Parent->Log->Append(Context, *this);
			Empty();
		}
		if (!OnCommit.IsEmpty())
		{
			Parent->Log->OnCommit.Append(MoveTemp(OnCommit));
		}
		if (!OnAbort.IsEmpty())
		{
			if (Parent->Log->SavedProperties.IsEmpty())
			{
				Parent->Log->SavedProperties = MoveTemp(SavedProperties);
				Parent->Log->OnAbort.Append(MoveTemp(OnAbort));
			}
			else
			{
				for (FAbortEntry& Entry : OnAbort)
				{
					if (Entry.Kind == FAbortEntry::EKind::Property)
					{
						bool bAlreadySaved = false;
						Parent->Log->SavedProperties.Add(Entry.SavedProperty.Address, &bAlreadySaved);
						if (bAlreadySaved)
						{
							continue;
						}
					}
					Parent->Log->OnAbort.Emplace(MoveTemp(Entry));
				}
			}
		}
		delete this;
	}
	else
	{
		Empty();
		OnAbort.Empty();
		for (TFunction<void()>& Callback : OnCommit)
		{
			Callback();
		}
		delete this;
	}
}

void FTransactionLog::Abort(FAccessContext Context)
{
	// Match AutoRTFM's abort order: destroy OnCommit functors first (they may capture
	// references to memory about to be reverted), undo writes, then replay saved properties
	// and OnAbort callbacks interleaved in LIFO order. Pop each entry so a reentrant Abort()
	// (e.g. from a runtime error inside an OnAbort callback) drains any remaining entries in order.
	OnCommit.Empty();
	if (!IsEmpty())
	{
		Backtrack(Context);
		Empty();
	}
	while (!OnAbort.IsEmpty())
	{
		FAbortEntry Entry = OnAbort.Pop(EAllowShrinking::No);
		if (Entry.Kind == FAbortEntry::EKind::Callback)
		{
			Entry.Callback();
		}
		else
		{
			// Copy rather than move so FVRestValueProperty::CopyValuesInternal runs GC write barriers on rollback.
			if (Entry.SavedProperty.Property->HasAllPropertyFlags(CPF_IsPlainOldData))
			{
				FMemory::Memcpy(Entry.SavedProperty.Address, Entry.SavedProperty.SavedData, Entry.SavedProperty.Property->GetSize());
			}
			else
			{
				Entry.SavedProperty.Property->CopyCompleteValue(Entry.SavedProperty.Address, Entry.SavedProperty.SavedData);
			}

			// Restoring native containers (arrays/maps/strings/optionals) may replace their backing storage,
			// invalidating any VNativeRefs pointing into them.
			Context.BumpWriteEpoch();
		}
	}
}

bool FAccessContext::IsUnwindingSlow() const
{
	FNativeFrame* Native = NativeFrame();
	return Native && Native->FailureContext->Transaction.IsUnwinding();
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
