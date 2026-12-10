// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraScriptAssetOperations.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Internationalization/Text.h"
#include "NiagaraScript.h"
#include "NiagaraScriptFactoryNew.h"
#include "Templates/UniquePtr.h"
#include "Tests/NiagaraEditorTestUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FNiagaraScriptVersionAssetOperationsSpec, "Niagara.Editor.AssetOperations.Scripts.Versions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraScript> Script;
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
END_DEFINE_SPEC(FNiagaraScriptVersionAssetOperationsSpec)

void FNiagaraScriptVersionAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		Script.Reset(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transactional));
		Script->SetUsage(ENiagaraScriptUsage::Module);
		UNiagaraScriptFactoryNew::InitializeScript(Script.Get());
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
	});

	AfterEach([this]()
	{
		Script.Reset();
		Transactions.Reset();
	});

	It("Enables, adds, exposes and deletes versions, each in one undo step", [this]()
	{
		const FGuid First = Script->GetExposedVersion().VersionGuid;
		const int32 QueueLength = GEditor->Trans->GetQueueLength();
		TestTrue(TEXT("Versioning is enabled"), EnableScriptVersioning(*Script));
		const FGuid Added = AddScriptVersion(*Script, 1, 1);
		TestTrue(TEXT("1.1 is added"), Added.IsValid() && Script->GetAllAvailableVersions().Num() == 2);
		TestEqual(TEXT("Without being exposed"), Script->GetExposedVersion().VersionGuid, First);
		TestTrue(TEXT("1.1 is exposed"), ExposeScriptVersion(*Script, Added));
		FText Reason;
		TestFalse(TEXT("1.0 cannot be deleted"), CanDeleteScriptVersion(*Script, First, Reason));
		TestTrue(TEXT("Exposing 1.0 again"), ExposeScriptVersion(*Script, First));
		TestTrue(TEXT("1.1 is deleted"), DeleteScriptVersion(*Script, Added));
		TestEqual(TEXT("Leaving 1.0"), Script->GetAllAvailableVersions().Num(), 1);
		TestEqual(TEXT("Each is one undo step"), GEditor->Trans->GetQueueLength(), QueueLength + 5);
		TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the deleted version"), Script->GetAllAvailableVersions().Num(), 2);
	});

	It("Refuses a version change, saying why and changing nothing", [this]()
	{
		const int32 QueueLength = GEditor->Trans->GetQueueLength();
		FText Reason;
		TestFalse(TEXT("Adding without versioning"), AddScriptVersion(*Script, 1, 1, &Reason).IsValid());
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("does not have versioning")));
		EnableScriptVersioning(*Script, nullptr, false);
		TestFalse(TEXT("Enabling it twice"), EnableScriptVersioning(*Script, &Reason));
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("already has versioning")));
		TestFalse(TEXT("Exposing the exposed one"), ExposeScriptVersion(*Script, Script->GetExposedVersion().VersionGuid, &Reason));
		TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("already the exposed one")));
		TestEqual(TEXT("Records nothing"), GEditor->Trans->GetQueueLength(), QueueLength);
		TestEqual(TEXT("And changes nothing"), Script->GetAllAvailableVersions().Num(), 1);
	});
}

#endif
