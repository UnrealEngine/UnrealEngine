// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraVersionAssetOperations.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Internationalization/Text.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraScript.h"
#include "NiagaraScriptFactoryNew.h"
#include "Templates/UniquePtr.h"
#include "Tests/NiagaraEditorTestUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FNiagaraVersionAssetOperationsSpec, "Niagara.Editor.AssetOperations.Versions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraScript> Script;
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
END_DEFINE_SPEC(FNiagaraVersionAssetOperationsSpec)

void FNiagaraVersionAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		Emitter.Reset(NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter.Get(), false);
		Script.Reset(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transactional));
		Script->SetUsage(ENiagaraScriptUsage::Module);
		UNiagaraScriptFactoryNew::InitializeScript(Script.Get());
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
	});

	AfterEach([this]()
	{
		Emitter.Reset();
		Script.Reset();
		Transactions.Reset();
	});

	It("Enables, adds, exposes and deletes versions of an emitter and a script, each in one undo step", [this]()
	{
		for (UObject* Asset : { static_cast<UObject*>(Emitter.Get()), static_cast<UObject*>(Script.Get()) })
		{
			FNiagaraVersionedObject* Versioned = Cast<UNiagaraEmitter>(Asset) != nullptr ? static_cast<FNiagaraVersionedObject*>(Cast<UNiagaraEmitter>(Asset)) : static_cast<FNiagaraVersionedObject*>(Cast<UNiagaraScript>(Asset));
			const FGuid First = Versioned->GetExposedVersion().VersionGuid;
			GEditor->Trans->Reset(NSLOCTEXT("NiagaraVersionAssetOperationsTests", "Pass", "Version test pass"));
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			TestTrue(TEXT("Versioning is enabled"), EnableVersioning(*Asset));
			const FGuid Added = AddVersion(*Asset, 1, 1);
			TestTrue(TEXT("1.1 is added"), Added.IsValid() && Versioned->GetAllAvailableVersions().Num() == 2);
			TestEqual(TEXT("Without being exposed"), Versioned->GetExposedVersion().VersionGuid, First);
			TestTrue(TEXT("1.1 is exposed"), ExposeVersion(*Asset, Added));
			FText Reason;
			TestFalse(TEXT("1.0 cannot be deleted"), CanDeleteVersion(*Asset, First, Reason));
			TestTrue(TEXT("Exposing 1.0 again"), ExposeVersion(*Asset, First));
			TestTrue(TEXT("1.1 is deleted"), DeleteVersion(*Asset, Added));
			TestEqual(TEXT("Leaving 1.0"), Versioned->GetAllAvailableVersions().Num(), 1);
			TestEqual(TEXT("Each is one undo step"), GEditor->Trans->GetQueueLength(), QueueLength + 5);
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo restores the deleted version"), Versioned->GetAllAvailableVersions().Num(), 2);
		}
	});

	It("Refuses what the version panel would, changing nothing", [this]()
	{
		FText Reason;
		TestFalse(TEXT("Adding without versioning"), CanAddVersion(*Emitter, 1, 1, Reason));
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("does not have versioning")));
		EnableVersioning(*Emitter, false);
		TestFalse(TEXT("Enabling it twice"), CanEnableVersioning(*Emitter, Reason));
		TestFalse(TEXT("Adding 1.0"), CanAddVersion(*Emitter, 1, 0, Reason));
		TestFalse(TEXT("Adding major version 0"), CanAddVersion(*Emitter, 0, 5, Reason));
		TestFalse(TEXT("Adding a negative minor version"), CanAddVersion(*Emitter, 2, -1, Reason));
		const FGuid Added = AddVersion(*Emitter, 2, 0, false);
		TestFalse(TEXT("Adding a version it has"), CanAddVersion(*Emitter, 2, 0, Reason));
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("already has version 2.0")));
		TestFalse(TEXT("Exposing an unknown version"), CanExposeVersion(*Emitter, FGuid::NewGuid(), Reason));
		TestFalse(TEXT("Exposing the exposed one"), CanExposeVersion(*Emitter, Emitter->GetExposedVersion().VersionGuid, Reason));
		TestFalse(TEXT("Deleting the exposed one"), CanDeleteVersion(*Emitter, Emitter->GetExposedVersion().VersionGuid, Reason));
		TestFalse(TEXT("Deleting an unknown version"), CanDeleteVersion(*Emitter, FGuid::NewGuid(), Reason));
		TestTrue(TEXT("Deleting another one is allowed"), CanDeleteVersion(*Emitter, Added, Reason));

		const int32 QueueLength = GEditor->Trans->GetQueueLength();
		TestFalse(TEXT("A refused add"), AddVersion(*Emitter, 1, 0).IsValid());
		TestFalse(TEXT("A refused delete"), DeleteVersion(*Emitter, Emitter->GetExposedVersion().VersionGuid));
		TestEqual(TEXT("Records nothing"), GEditor->Trans->GetQueueLength(), QueueLength);
		TestEqual(TEXT("And changes nothing"), Emitter->GetAllAvailableVersions().Num(), 2);

		UObject* NotVersioned = NewObject<UPackage>(GetTransientPackage());
		TestFalse(TEXT("Another kind of object"), CanEnableVersioning(*NotVersioned, Reason));
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("not an emitter or script")));
	});
}

#endif
