// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/ScriptReferenceIndex.h"

#if WITH_EDITOR

#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Verse/VerseUObjectBinding.h"

#include <atomic>

namespace UE::ScriptReferenceIndex::Private
{
	// For each class referred to, the classes referring to it; for each of those, the keys it is under, to take it out
	// before it is indexed again; and the classes marked to be indexed again. Keys are object keys, so that a class
	// destroyed and another made at its address are not confused; referring classes are pointers, each taken out as it
	// is destroyed. Any thread that loads a struct marks its class, hence the mutex.
	struct FIndex
	{
		FTransactionallySafeCriticalSection Mutex;
		TMap<FObjectKey, TSet<UClass*>> ReferencingClasses;
		TMap<UClass*, TArray<FObjectKey>> IndexedUnder;
		TSet<UClass*> MarkedClasses;
	};

	// Never freed, as structs are destroyed late in a shutdown. Native structs link before this exists; they are not indexed.
	static FIndex* const GIndex = new FIndex();

	// The index is kept only under the Verse UObject binding, whose classes are the ones a query is made for. A change
	// reported while the binding is off is not recorded; this notes that one was, so that the first query made with the
	// binding on marks every loaded class first.
	static std::atomic<bool> GMissedChanges{ false };

	static void MarkAllClasses(FIndex& Index)
	{
		for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
		{
			if (!ClassIt->IsNative())
			{
				Index.MarkedClasses.Add(*ClassIt);
			}
		}
	}

	// A class's references count as its own, a function's as its owner class's. A struct no class owns, such as a
	// user-defined struct, is not indexed.
	static UClass* GetIndexedClass(UStruct* Struct)
	{
		UClass* Class = Cast<UClass>(Struct);
		return Class ? Class : Struct->GetOwnerClass();
	}

	// The keys a reference to the object goes under: the object if it is a class, and each class it is in, native ones
	// left out.
	static void AppendIndexKeys(UObject* Referenced, TArray<FObjectKey>& Keys)
	{
		for (UObject* Object = Referenced; Object; Object = Object->GetOuter())
		{
			if (UClass* Class = Cast<UClass>(Object); Class && !Class->IsNative())
			{
				Keys.AddUnique(FObjectKey(Class));
			}
		}
	}

	static void Unindex(FIndex& Index, UClass* Class)
	{
		TArray<FObjectKey> Keys;
		if (Index.IndexedUnder.RemoveAndCopyValue(Class, Keys))
		{
			for (const FObjectKey& Key : Keys)
			{
				if (TSet<UClass*>* Classes = Index.ReferencingClasses.Find(Key))
				{
					Classes->Remove(Class);
					if (Classes->IsEmpty())
					{
						Index.ReferencingClasses.Remove(Key);
					}
				}
			}
		}
	}

	static void IndexClass(FIndex& Index, UClass* Class)
	{
		TArray<FObjectKey> Keys;
		for (const TObjectPtr<UObject>& Referenced : Class->ScriptAndPropertyObjectReferences)
		{
			AppendIndexKeys(Referenced.Get(), Keys);
		}
		for (TFieldIterator<UFunction> FunctionIt(Class, EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
		{
			for (const TObjectPtr<UObject>& Referenced : FunctionIt->ScriptAndPropertyObjectReferences)
			{
				AppendIndexKeys(Referenced.Get(), Keys);
			}
		}
		for (const FObjectKey& Key : Keys)
		{
			Index.ReferencingClasses.FindOrAdd(Key).Add(Class);
		}
		if (!Keys.IsEmpty())
		{
			Index.IndexedUnder.Add(Class, MoveTemp(Keys));
		}
	}

	// A class still loading on another thread, which may be writing its arrays, stays marked for a later query. A class
	// being destroyed is only taken out.
	static void IndexMarkedClasses(FIndex& Index)
	{
		for (TSet<UClass*>::TIterator It(Index.MarkedClasses); It; ++It)
		{
			UClass* Class = *It;
			if (Class->HasAnyInternalFlags(EInternalObjectFlags::Async | EInternalObjectFlags_AsyncLoading))
			{
				continue;
			}
			Unindex(Index, Class);
			if (!Class->HasAnyFlags(RF_BeginDestroyed))
			{
				IndexClass(Index, Class);
			}
			It.RemoveCurrent();
		}
	}

	// Whether the struct's bytecode or properties refer to the class or to an object in it. Bytecode holds raw pointers
	// to members, which the array records by their owner; a typed property is recorded by its class, a called function
	// by itself.
	static bool RefersToClass(const UStruct* Struct, const UClass* Class)
	{
		for (const TObjectPtr<UObject>& Referenced : Struct->ScriptAndPropertyObjectReferences)
		{
			if (Referenced == Class || (Referenced && Referenced->IsIn(Class)))
			{
				return true;
			}
		}
		return false;
	}

	static bool ClassRefersToClass(const UClass* Referencing, const UClass* Class)
	{
		if (RefersToClass(Referencing, Class))
		{
			return true;
		}
		for (TFieldIterator<UFunction> FunctionIt(Referencing, EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
		{
			if (RefersToClass(*FunctionIt, Class))
			{
				return true;
			}
		}
		return false;
	}

	void OnStructDestroyed(UStruct* Struct)
	{
		if (Struct->IsNative())
		{
			return;
		}
		if (UClass* Class = Cast<UClass>(Struct))
		{
			UE::TUniqueLock Lock(GIndex->Mutex);
			GIndex->MarkedClasses.Remove(Class);
			Unindex(*GIndex, Class);
		}
	}
}

void UE::ScriptReferenceIndex::GetReferencingClasses(const UClass* Class, TArray<UClass*>& OutClasses)
{
	using namespace UE::ScriptReferenceIndex::Private;
	if (!UE::Private::GIsVerseUObjectBindingActive)
	{
		return;
	}
	UE::TUniqueLock Lock(GIndex->Mutex);
	if (GMissedChanges.exchange(false))
	{
		MarkAllClasses(*GIndex);
	}
	IndexMarkedClasses(*GIndex);
	if (const TSet<UClass*>* Classes = GIndex->ReferencingClasses.Find(FObjectKey(Class)))
	{
		for (UClass* Referencing : *Classes)
		{
			if (Referencing != Class && IsValid(Referencing) && !Referencing->HasAnyFlags(RF_BeginDestroyed) && ClassRefersToClass(Referencing, Class))
			{
				OutClasses.Add(Referencing);
			}
		}
	}
}

void UE::ScriptReferenceIndex::NotifyReferencesChanged(UStruct* Struct)
{
	using namespace UE::ScriptReferenceIndex::Private;
	// Native code refers only to native objects, which are not indexed; and native structs link before the index exists.
	if (Struct->IsNative())
	{
		return;
	}
	if (!UE::Private::GIsVerseUObjectBindingActive)
	{
		if (!GMissedChanges.load(std::memory_order_relaxed))
		{
			GMissedChanges.store(true);
		}
		return;
	}
	// A struct being destroyed, or one whose class is, is not marked: the class is taken out as it is destroyed
	// (OnStructDestroyed), and a mark made after that would outlive it.
	if (Struct->HasAnyFlags(RF_BeginDestroyed))
	{
		return;
	}
	if (UClass* Class = GetIndexedClass(Struct); Class && !Class->HasAnyFlags(RF_BeginDestroyed))
	{
		UE::TUniqueLock Lock(GIndex->Mutex);
		GIndex->MarkedClasses.Add(Class);
	}
}

#endif // WITH_EDITOR
