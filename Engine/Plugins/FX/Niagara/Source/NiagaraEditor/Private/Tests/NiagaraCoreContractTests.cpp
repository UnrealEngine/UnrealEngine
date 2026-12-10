// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Hash/xxhash.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/Guid.h"
#include "NiagaraCompileHash.h"
#include "NiagaraDeterministicIds.h"
#include "NiagaraSpriteRendererProperties.h"
#include "ScopedTransaction.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/NiagaraCompileIdTestTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace NiagaraCoreContractTestsPrivate
{
	UPackage* CreateTempPackage()
	{
		return CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraCoreContractTests_%s"), *FGuid::NewGuid().ToString()));
	}

	/** Moves an object out of its path so that a new object can be created at the same path, as deleting it in the editor does. */
	void DiscardObject(UObject* Object)
	{
		if (Object != nullptr)
		{
			Object->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
			Object->MarkAsGarbage();
		}
	}
}

/**
 * Change tracking ids and MergeIds may be derived from an object's path only while saved data is being rebuilt. If they are
 * derived too eagerly, a renderer, node or emitter created by a user edit reuses the id of the object it replaced, and child
 * emitters apply the deleted object's overrides to it. These cases pin the negative rules that the stability tests cannot see.
 */
BEGIN_DEFINE_SPEC(FNiagaraDeterministicIdRulesSpec, "Niagara.Core.DeterministicIds.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TArray<TStrongObjectPtr<UObject>> CreatedObjects;

	template<typename ObjectType>
	ObjectType* CreateObject(UObject* Outer, FName Name)
	{
		ObjectType* Object = NewObject<ObjectType>(Outer, Name);
		CreatedObjects.Emplace(Object);
		return Object;
	}
END_DEFINE_SPEC(FNiagaraDeterministicIdRulesSpec)

void FNiagaraDeterministicIdRulesSpec::Define()
{
	using namespace UE::Niagara::DeterministicIds;
	using namespace NiagaraCoreContractTestsPrivate;

	AfterEach([this]()
	{
		for (TStrongObjectPtr<UObject>& Object : CreatedObjects)
		{
			if (Object.IsValid() && IsValidChecked(Object.Get()))
			{
				DiscardObject(Object.Get());
			}
		}
		CreatedObjects.Reset();
	});

	It(TEXT("LoadFixupOnlyInsideScope"), [this]()
	{
		UNiagaraMergeableTestObject* Owner = CreateObject<UNiagaraMergeableTestObject>(CreateTempPackage(), TEXT("Owner"));
		TestTrue(TEXT("An object in a saved package with no open transaction may derive ids"), CanDeriveId(Owner));
		TestFalse(TEXT("Outside PostLoad and any fix-up scope this is not a load fix-up"), IsLoadFixup());
		TestFalse(TEXT("Outside PostLoad and any fix-up scope ids stay random (an interactive edit)"), IsEnabled(Owner));
		{
			FLoadFixupScope Scope(ELoadFixupSource::SavedData);
			TestTrue(TEXT("A SavedData fix-up scope is a load fix-up"), IsLoadFixup());
			TestTrue(TEXT("Inside a SavedData fix-up scope ids are derived"), IsEnabled(Owner));
		}
		{
			FLoadFixupScope Scope(ELoadFixupSource::Compile);
			TestTrue(TEXT("A Compile fix-up scope is a load fix-up"), IsLoadFixup());
			TestTrue(TEXT("Inside a Compile fix-up scope with no transaction ids are derived"), IsEnabled(Owner));
		}
		TestFalse(TEXT("Closing the scopes ends the load fix-up"), IsLoadFixup());
		TestFalse(TEXT("Closing the scopes makes ids random again"), IsEnabled(Owner));
	});

	It(TEXT("CompileScopeInTransactionStaysRandom"), [this]()
	{
		UNiagaraMergeableTestObject* Owner = CreateObject<UNiagaraMergeableTestObject>(CreateTempPackage(), TEXT("Owner"));
		if (!TestTrue(TEXT("No transaction is open before the test opens one"), GUndo == nullptr && GEditor->Trans != nullptr && !GEditor->Trans->IsActive()))
		{
			return;
		}
		FScopedTransaction Transaction(FText::FromString(TEXT("Niagara deterministic id rules test")));
		if (TestNotNull(TEXT("The scoped transaction is active"), GUndo))
		{
			FLoadFixupScope Scope(ELoadFixupSource::Compile);
			TestFalse(TEXT("A compile started inside a transaction belongs to the user edit, so ids may not be derived"), CanDeriveId(Owner));
			TestFalse(TEXT("A compile started inside a transaction keeps random ids"), IsEnabled(Owner));
		}
		// Nothing was recorded; cancelling leaves the undo history as it was.
		Transaction.Cancel();
	});

	It(TEXT("SavedDataScopeInTransactionDerives"), [this]()
	{
		UNiagaraMergeableTestObject* Owner = CreateObject<UNiagaraMergeableTestObject>(CreateTempPackage(), TEXT("Owner"));
		if (!TestTrue(TEXT("No transaction is open before the test opens one"), GUndo == nullptr && GEditor->Trans != nullptr && !GEditor->Trans->IsActive()))
		{
			return;
		}
		FScopedTransaction Transaction(FText::FromString(TEXT("Niagara deterministic id rules test")));
		if (TestNotNull(TEXT("The scoped transaction is active"), GUndo))
		{
			TestFalse(TEXT("Inside a transaction an interactive edit may not derive ids"), CanDeriveId(Owner));
			FLoadFixupScope Scope(ELoadFixupSource::SavedData);
			TestTrue(TEXT("Saved data rebuilt inside a transaction (an asset loaded during an edit) may derive ids"), CanDeriveId(Owner));
			TestTrue(TEXT("Saved data rebuilt inside a transaction gets derived ids"), IsEnabled(Owner));
		}
		Transaction.Cancel();
	});

	It(TEXT("TransientOwnerDerivesOnlyInMergeCopy"), [this]()
	{
		UNiagaraMergeableTestObject* Emitter = CreateObject<UNiagaraMergeableTestObject>(CreateTempPackage(), TEXT("Emitter"));
		UNiagaraMergeableTestObject* TransientOwner = CreateObject<UNiagaraMergeableTestObject>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UNiagaraMergeableTestObject::StaticClass()));
		TestFalse(TEXT("An object in the transient package may not derive ids"), CanDeriveId(TransientOwner));

		UPackage* TransientFlaggedPackage = CreateTempPackage();
		TransientFlaggedPackage->SetFlags(RF_Transient);
		UNiagaraMergeableTestObject* OwnerInTransientPackage = CreateObject<UNiagaraMergeableTestObject>(TransientFlaggedPackage, TEXT("Owner"));
		TestFalse(TEXT("An object in a package flagged transient may not derive ids"), CanDeriveId(OwnerInTransientPackage));

		const FGuid Version = FGuid::NewGuid();
		UNiagaraMergeableTestObject* CopyChild = nullptr;
		{
			FMergeCopyScope MergeCopyScope(*Emitter, Version);
			UNiagaraMergeableTestObject* Copy = CreateObject<UNiagaraMergeableTestObject>(GetTransientPackage(), MergeCopyScope.ReserveCopyName());
			CopyChild = CreateObject<UNiagaraMergeableTestObject>(Copy, TEXT("Child"));
			TestTrue(TEXT("Inside the merge copy scope the copy may derive ids"), CanDeriveId(Copy));
			TestTrue(TEXT("Inside the merge copy scope objects nested in the copy may derive ids"), CanDeriveId(CopyChild));
			TestFalse(TEXT("Inside the merge copy scope other transient objects still may not derive ids"), CanDeriveId(TransientOwner));
		}
		TestFalse(TEXT("After the merge copy scope closes the copy's objects may no longer derive ids"), CanDeriveId(CopyChild));
	});

	It(TEXT("InteractiveRendererGetsNewMergeIdAtDeletedPath"), [this]()
	{
		UPackage* Package = CreateTempPackage();
		UNiagaraMergeableTestObject* Emitter = CreateObject<UNiagaraMergeableTestObject>(Package, TEXT("Emitter"));
		const FName RendererName(TEXT("SpriteRenderer"));
		auto CreateRendererMergeId = [this, Emitter, RendererName]()
		{
			UNiagaraSpriteRendererProperties* Renderer = CreateObject<UNiagaraSpriteRendererProperties>(Emitter, RendererName);
			const FGuid MergeId = Renderer->GetMergeId();
			DiscardObject(Renderer);
			return MergeId;
		};

		FGuid LoadMergeIdA;
		FGuid LoadMergeIdB;
		{
			FLoadFixupScope Scope(ELoadFixupSource::SavedData);
			LoadMergeIdA = CreateRendererMergeId();
			LoadMergeIdB = CreateRendererMergeId();
		}
		TestTrue(TEXT("Load fix-up creates valid renderer MergeIds"), LoadMergeIdA.IsValid() && LoadMergeIdB.IsValid());
		TestEqual(TEXT("A renderer created by a load fix-up at the same path gets the same MergeId (control)"), LoadMergeIdB.ToString(), LoadMergeIdA.ToString());

		const FGuid DeletedMergeId = CreateRendererMergeId();
		const FGuid NewMergeId = CreateRendererMergeId();
		TestTrue(TEXT("An interactively created renderer has a valid MergeId"), NewMergeId.IsValid());
		TestNotEqual(TEXT("A renderer created interactively at a deleted renderer's path gets a new MergeId (else children apply the deleted renderer's overrides)"), NewMergeId.ToString(), DeletedMergeId.ToString());
		TestNotEqual(TEXT("An interactively created renderer does not get the load-derived MergeId of its path"), NewMergeId.ToString(), LoadMergeIdA.ToString());
	});
}

/**
 * Merge equality decides whether a child emitter's renderer or data interface differs from its parent's. If it compares
 * transient state or misses persistent state, inheritance diffs report false overrides or drop real ones.
 */
BEGIN_DEFINE_SPEC(FNiagaraMergeableSpec, "Niagara.Core.Mergeable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TArray<TStrongObjectPtr<UObject>> CreatedObjects;

	/**
	 * MergeId is itself a persistent property, and merging compares objects that share it (a parent's renderer and the
	 * child's copy of it). Objects created after the first one copy its MergeId, so only the property under test differs.
	 */
	template<typename ObjectType>
	ObjectType* CreateObject(int32 Value, int32 TransientValue)
	{
		ObjectType* Object = NewObject<ObjectType>(GetTransientPackage());
		Object->Value = Value;
		Object->TransientValue = TransientValue;
		if (CreatedObjects.Num() > 0)
		{
			const FProperty* MergeIdProperty = UNiagaraMergeable::StaticClass()->FindPropertyByName(TEXT("MergeId"));
			if (MergeIdProperty != nullptr)
			{
				MergeIdProperty->CopyCompleteValue_InContainer(Object, CreatedObjects[0].Get());
			}
		}
		CreatedObjects.Emplace(Object);
		return Object;
	}
END_DEFINE_SPEC(FNiagaraMergeableSpec)

void FNiagaraMergeableSpec::Define()
{
	AfterEach([this]()
	{
		for (TStrongObjectPtr<UObject>& Object : CreatedObjects)
		{
			if (Object.IsValid())
			{
				Object->MarkAsGarbage();
			}
		}
		CreatedObjects.Reset();
	});

	It(TEXT("EqualsComparesPersistentProperties"), [this]()
	{
		UNiagaraMergeableTestObject* A = CreateObject<UNiagaraMergeableTestObject>(1, 0);
		UNiagaraMergeableTestObject* Same = CreateObject<UNiagaraMergeableTestObject>(1, 0);
		UNiagaraMergeableTestObject* Different = CreateObject<UNiagaraMergeableTestObject>(2, 0);
		TestEqual(TEXT("The fixture objects share a MergeId"), Same->GetMergeId().ToString(), A->GetMergeId().ToString());
		TestTrue(TEXT("Two mergeables with the same persistent values are equal"), A->Equals(Same));
		TestFalse(TEXT("Mergeables that differ in a persistent property are not equal"), A->Equals(Different));
		TestFalse(TEXT("A mergeable is not equal to null"), A->Equals(nullptr));
	});

	It(TEXT("EqualsIgnoresTransientProperties"), [this]()
	{
		UNiagaraMergeableTestObject* A = CreateObject<UNiagaraMergeableTestObject>(1, 10);
		UNiagaraMergeableTestObject* B = CreateObject<UNiagaraMergeableTestObject>(1, 20);
		TestTrue(TEXT("Mergeables that differ only in a transient property are equal"), A->Equals(B));
	});

	It(TEXT("EqualsIsFalseAcrossClasses"), [this]()
	{
		UNiagaraMergeableTestObject* A = CreateObject<UNiagaraMergeableTestObject>(1, 0);
		UNiagaraMergeableOtherTestObject* Other = CreateObject<UNiagaraMergeableOtherTestObject>(1, 0);
		TestEqual(TEXT("The fixture objects share a MergeId, so only the class differs"), Other->GetMergeId().ToString(), A->GetMergeId().ToString());
		TestFalse(TEXT("Mergeables of different classes with the same values are not equal"), A->Equals(Other));

		// A subclass shares every property of its base, so only an exact class comparison tells them apart; an IsA check
		// would let a derived renderer or data interface compare equal to its parent's base-class object.
		UNiagaraMergeableDerivedTestObject* Derived = CreateObject<UNiagaraMergeableDerivedTestObject>(1, 0);
		TestEqual(TEXT("The derived fixture shares the MergeId, so only the class differs"), Derived->GetMergeId().ToString(), A->GetMergeId().ToString());
		TestFalse(TEXT("A mergeable is not equal to an object of a derived class with the same values"), A->Equals(Derived));
	});

	It(TEXT("DuplicateGetsNewMergeId"), [this]()
	{
		UNiagaraMergeableTestObject* Source = CreateObject<UNiagaraMergeableTestObject>(7, 0);
		UNiagaraMergeableTestObject* Duplicate = Source->DuplicateWithNewMergeId(GetTransientPackage());
		CreatedObjects.Emplace(Duplicate);
		TestEqual(TEXT("The duplicate copies the persistent properties"), Duplicate->Value, 7);
		TestTrue(TEXT("The duplicate has a valid MergeId"), Duplicate->GetMergeId().IsValid());
		TestNotEqual(TEXT("The duplicate gets a MergeId different from its source (else both merge as one object)"), Duplicate->GetMergeId().ToString(), Source->GetMergeId().ToString());
	});
}

/**
 * FNiagaraCompileHash values and their string form are DDC key material. They must equal XXH64 of the hashed bytes and its
 * standard hex form, and survive serialization, or compiled data cached by one process is not found (or wrongly found) by another.
 */
BEGIN_DEFINE_SPEC(FNiagaraCompileHashSpec, "Niagara.Core.CompileHash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	static TArray<uint8> MakeBuffer()
	{
		TArray<uint8> Buffer;
		for (int32 Index = 0; Index < 61; ++Index)
		{
			Buffer.Add(uint8(Index * 37 + 11));
		}
		return Buffer;
	}
END_DEFINE_SPEC(FNiagaraCompileHashSpec)

void FNiagaraCompileHashSpec::Define()
{
	It(TEXT("HashAndStringFormMatchXxHash64"), [this]()
	{
		TestFalse(TEXT("A default constructed hash (zero) is invalid"), FNiagaraCompileHash().IsValid());
		TestEqual(TEXT("An invalid hash prints as Invalid"), FNiagaraCompileHash().ToString(), FString(TEXT("Invalid")));

		const TArray<uint8> Buffer = MakeBuffer();
		const FXxHash64 Expected = FXxHash64::HashBuffer(Buffer.GetData(), Buffer.Num());
		const FNiagaraCompileHash Hash = FNiagaraCompileHash::HashBuffer(Buffer.GetData(), Buffer.Num());
		TestTrue(TEXT("The hash of a non-empty buffer is valid"), Hash.IsValid());
		TestEqual(TEXT("HashBuffer equals XXH64 of the same bytes"), Hash.GetHash(), Expected.Hash);
		// DDC keys are compared as strings, so the forms must match exactly, case included.
		TestEqualSensitive(TEXT("The string form equals the XXH64 hex form used in DDC keys"), Hash.ToString(), LexToString(Expected));
		TestEqualSensitive(TEXT("The string builder form equals the XXH64 string builder form"), WriteToString<32>(Hash).ToView(), WriteToString<32>(Expected).ToView());
	});

	It(TEXT("ArchiveRoundTripKeepsValue"), [this]()
	{
		const TArray<uint8> Buffer = MakeBuffer();
		FNiagaraCompileHash Hash = FNiagaraCompileHash::HashBuffer(Buffer.GetData(), Buffer.Num());

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		Writer << Hash;
		TestEqual(TEXT("The hash serializes as its 8 byte value"), Bytes.Num(), 8);

		FNiagaraCompileHash Loaded;
		FMemoryReader Reader(Bytes);
		Reader << Loaded;
		TestEqual(TEXT("A memory archive round trip keeps the hash value"), Loaded.GetHash(), Hash.GetHash());
		TestTrue(TEXT("A round-tripped hash compares equal to the original"), Loaded == Hash);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
