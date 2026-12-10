// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMPredictsMutation.h"

#include "UObject/UnrealType.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMVerseClass.h"

namespace Verse
{
namespace
{
TFunction<void(UObject*, const FAnsiString&)> FieldChangedHandler;

AUTORTFM_DISABLE void Notify(const FPredictsLogEntry& Entry)
{
	if (!FieldChangedHandler)
	{
		return;
	}

	FieldChangedHandler(Entry.Owner, *Entry.FieldName);
}

AUTORTFM_DISABLE const FAnsiString* FindFieldName(UObject* Owner, const FProperty* Property)
{
	const UVerseClass* Class = Cast<UVerseClass>(Owner->GetClass());
	return Class ? Class->FindPredictsVarName(Property) : nullptr;
}

AUTORTFM_DISABLE void LogOrNotify(FAllocationContext Context, const FPredictsLogEntry& Entry)
{
	if (FTransaction* Transaction = Context.CurrentTransaction())
	{
		Transaction->PredictsWriteLog.Add(Context, Entry);
	}
	else
	{
		Notify(Entry);
	}
}
} // namespace

void FPredictsWriteLog::Flush(FAllocationContext Context)
{
	TArray<FPredictsLogEntry> Entries;
	ForEach([&Entries](const FPredictsLogEntry& Entry) { Entries.Add(Entry); });
	Empty();

	Context.OnCommit([Entries = MoveTemp(Entries)] {
		for (const FPredictsLogEntry& Entry : Entries)
		{
			Notify(Entry);
		}
	});
}

#if !WITH_ENGINE
void FPredictsMutation::FlushPendingWrites()
{
	FAllocationContext Context = FAllocationContextPromise{};
	for (FTransaction* Transaction = Context.CurrentTransaction(); Transaction; Transaction = Transaction->Parent)
	{
		Transaction->PredictsWriteLog.ForEach([](const FPredictsLogEntry& Entry) { Notify(Entry); });
		Transaction->PredictsWriteLog.Empty();
	}
}
#endif

void FPredictsMutation::SetFieldChangedHandler(TFunction<void(UObject*, const FAnsiString&)> Handler)
{
	FieldChangedHandler = MoveTemp(Handler);
}

void FPredictsMutation::BindSlow(FAllocationContext Context, UObject* Owner, const VShape::VEntry& Field, VValue FieldValue)
{
	VRef* Ref = FieldValue.DynamicCast<VRef>();
	if (!Ref || Ref->GetPredictsOwner().ExtractUObject() == Owner)
	{
		return;
	}

	if (const FAnsiString* FieldName = FindFieldName(Owner, Field.UProperty))
	{
		Ref->SetPredictsField(Context, VValue{Owner}, *FieldName);
	}
}

void FPredictsMutation::WriteRef(FAllocationContext Context, VRef& Ref, VValue Owner, const FAnsiString& FieldName)
{
	if (!FieldChangedHandler)
	{
		return;
	}

	LogOrNotify(Context, FPredictsLogEntry{&Ref, Owner.ExtractUObject(), &FieldName});
}

void FPredictsMutation::WriteNative(FAllocationContext Context, UObject* Owner, FProperty* Property)
{
	if (!FieldChangedHandler)
	{
		return;
	}

	const FAnsiString* FieldName = FindFieldName(Owner, Property);
	if (!FieldName)
	{
		return;
	}

	void* FieldAddress = Property->ContainerPtrToValuePtr<void>(Owner);
	LogOrNotify(Context, FPredictsLogEntry{FieldAddress, Owner, FieldName});
}
} // namespace Verse

#endif
