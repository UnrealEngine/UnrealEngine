// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraEmitterAssetOperations.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Internationalization/Text.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "Templates/UniquePtr.h"
#include "Tests/NiagaraEditorTestUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FNiagaraEmitterAssetOperationsSpec, "Niagara.Editor.AssetOperations.Emitter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Parent;
	TStrongObjectPtr<UNiagaraEmitter> Emitter;

	FVersionedNiagaraEmitter Exposed(UNiagaraEmitter* InEmitter) const
	{
		return FVersionedNiagaraEmitter(InEmitter, InEmitter->GetExposedVersion().VersionGuid);
	}
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
END_DEFINE_SPEC(FNiagaraEmitterAssetOperationsSpec)

void FNiagaraEmitterAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEmitterParentTest_%s"), *FGuid::NewGuid().ToString()));
		Parent.Reset(NewObject<UNiagaraEmitter>(Package, FName("Parent"), RF_Public | RF_Standalone | RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(Parent.Get(), false);
		Emitter.Reset(NewObject<UNiagaraEmitter>(Package, FName("Emitter"), RF_Public | RF_Standalone | RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter.Get(), false);
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
	});

	AfterEach([this]()
	{
		for (UNiagaraEmitter* Asset : { Parent.Get(), Emitter.Get() })
		{
			Asset->ClearFlags(RF_Public | RF_Standalone);
		}
		Parent.Reset();
		Emitter.Reset();
		Transactions.Reset();
	});

	It("Sets a parent and merges from it, then removes it, each in one undo step", [this]()
	{
		const int32 QueueLength = GEditor->Trans->GetQueueLength();
		TArray<INiagaraMergeManager::FMergeEmitterResults> Results;
		TestTrue(TEXT("The parent is set and merged"), SetEmitterParent(Exposed(Emitter.Get()), Exposed(Parent.Get()), nullptr, nullptr, &Results));
		TestTrue(TEXT("With the merge results"), Results.Num() > 0);
		TestTrue(TEXT("The emitter inherits from the parent"), Emitter->GetLatestEmitterData()->GetParent().Emitter.Get() == Parent.Get());
		TestTrue(TEXT("The parent is removed"), RemoveEmitterParent(Exposed(Emitter.Get())));
		TestNull(TEXT("The emitter no longer inherits"), Emitter->GetLatestEmitterData()->GetParent().Emitter.Get());
		TestEqual(TEXT("Each is one undo step"), GEditor->Trans->GetQueueLength(), QueueLength + 2);
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the parent"), Emitter->GetLatestEmitterData()->GetParent().Emitter.Get() == Parent.Get());
	});

	It("Reports success for one version while another version has no parent", [this]()
	{
		Emitter->EnableVersioning();
		const FGuid Unparented = Emitter->GetExposedVersion().VersionGuid;
		const FGuid Second = Emitter->AddNewVersion(2, 0);
		TestTrue(TEXT("Setting the parent of 2.0 succeeds"), SetEmitterParent(FVersionedNiagaraEmitter(Emitter.Get(), Second), Exposed(Parent.Get()), nullptr, nullptr, nullptr, false));
		TestTrue(TEXT("2.0 inherits from the parent"), Emitter->GetEmitterData(Second)->GetParent().Emitter.Get() == Parent.Get());
		TestNull(TEXT("1.0 still has no parent"), Emitter->GetEmitterData(Unparented)->GetParent().Emitter.Get());
	});

	It("Refuses a parent that inherits from the asset an editor copy is saved over", [this]()
	{
		SetEmitterParent(Exposed(Parent.Get()), Exposed(Emitter.Get()), nullptr, nullptr, nullptr, false);
		TStrongObjectPtr<UNiagaraEmitter> Copy(CastChecked<UNiagaraEmitter>(StaticDuplicateObject(Emitter.Get(), GetTransientPackage())));
		FText Reason;
		TestTrue(TEXT("Without the asset the copy is not seen as an ancestor"), CanSetEmitterParent(Exposed(Copy.Get()), Exposed(Parent.Get()), Reason));
		TestFalse(TEXT("With the asset it is"), SetEmitterParent(Exposed(Copy.Get()), Exposed(Parent.Get()), Emitter.Get(), &Reason));
		TestTrue(TEXT("Saying why"), Reason.ToString().Contains(TEXT("cannot inherit from itself")));
		TestNull(TEXT("And changes nothing"), Copy->GetLatestEmitterData()->GetParent().Emitter.Get());
	});

	It("Refuses a parent that is not an asset or inherits from the emitter, changing nothing", [this]()
	{
		SetEmitterParent(Exposed(Emitter.Get()), Exposed(Parent.Get()), nullptr, nullptr, nullptr, false);
		FText Reason;
		TestFalse(TEXT("The emitter as its own parent"), CanSetEmitterParent(Exposed(Emitter.Get()), Exposed(Emitter.Get()), Reason));
		TestFalse(TEXT("A parent that inherits from the emitter"), CanSetEmitterParent(Exposed(Parent.Get()), Exposed(Emitter.Get()), Reason));
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("cannot inherit from itself")));
		Parent->EnableVersioning();
		TestFalse(TEXT("A version the parent does not have"), CanSetEmitterParent(Exposed(Emitter.Get()), FVersionedNiagaraEmitter(Parent.Get(), FGuid::NewGuid()), Reason));

		TStrongObjectPtr<UNiagaraEmitter> NotAsset(NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(NotAsset.Get(), false);
		TestFalse(TEXT("An emitter that is not an asset"), CanSetEmitterParent(Exposed(Emitter.Get()), Exposed(NotAsset.Get()), Reason));
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("not an emitter asset")));

		const int32 QueueLength = GEditor->Trans->GetQueueLength();
		FText SetReason;
		TestFalse(TEXT("A refused set"), SetEmitterParent(Exposed(Parent.Get()), Exposed(Emitter.Get()), nullptr, &SetReason));
		TestTrue(TEXT("Saying why"), SetReason.ToString().Contains(TEXT("cannot inherit from itself")));
		FText RemoveReason;
		TestFalse(TEXT("Removing a parent the emitter does not have"), RemoveEmitterParent(Exposed(Parent.Get()), &RemoveReason));
		TestTrue(TEXT("Saying why"), RemoveReason.ToString().Contains(TEXT("does not inherit")));
		TestEqual(TEXT("Records nothing"), GEditor->Trans->GetQueueLength(), QueueLength);
		TestNull(TEXT("And changes nothing"), Parent->GetLatestEmitterData()->GetParent().Emitter.Get());
	});
}

#endif
