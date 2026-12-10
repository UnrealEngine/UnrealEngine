// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraSimulationStageAssetOperations.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "EditApi/NiagaraEditApiLightweight.h"
#include "EditApi/NiagaraEditApiSimulationStages.h"
#include "EditApi/NiagaraEditApiSubsystem.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraEditApiSimulationStagesTestsPrivate
{

/** The API as Python reaches it, unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem).simulation_stages. */
UNiagaraEditApiSimulationStages* Api()
{
	return GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->SimulationStages;
}

}

BEGIN_DEFINE_SPEC(FNiagaraEditApiSimulationStagesSpec, "Niagara.Editor.EditApi.SimulationStages", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	FNiagaraEmitterHandle EmitterHandle;
	UNiagaraSimulationStageBase* InheritedStage = nullptr;

	/** Script errors Call raised, which Python turns into exceptions. */
	FString CaptureScriptErrors(TFunction<void()>&& Call)
	{
		// The capture claims the error but ThrowScriptException still logs it, and these errors are expected.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void TestRaised(const TCHAR* What, TFunction<void()>&& Call, const FString& Needle)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises mentioning '%s': %s"), What, *Needle, *Error), !Error.IsEmpty() && Error.Contains(Needle));
	}

	void TestNotRaised(const TCHAR* What, TFunction<void()>&& Call)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises nothing: %s"), What, *Error), Error.IsEmpty());
	}

	FVersionedNiagaraEmitterData* EmitterData() const
	{
		return System->GetEmitterHandles()[0].GetEmitterData();
	}

	UNiagaraSimulationStageBase* Add(int32 Index)
	{
		return NiagaraEditApiSimulationStagesTestsPrivate::Api()->AddSimulationStage(System.Get(), EmitterHandle, UNiagaraSimulationStageGeneric::StaticClass(), Index);
	}

	TArray<UNiagaraSimulationStageBase*> Stages() const
	{
		return TArray<UNiagaraSimulationStageBase*>(EmitterData()->GetSimulationStages());
	}

	FString LastTransactionTitle() const
	{
		const FTransaction* Transaction = Transactions->GetQueueLength() > 0 ? Transactions->GetTransaction(Transactions->GetQueueLength() - 1) : nullptr;
		return Transaction ? Transaction->GetTitle().ToString() : FString();
	}
END_DEFINE_SPEC(FNiagaraEditApiSimulationStagesSpec)

void FNiagaraEditApiSimulationStagesSpec::Define()
{
	using namespace NiagaraEditApiSimulationStagesTestsPrivate;

	BeforeEach([this]()
	{
		// Keep editor undo callbacks while isolating history from existing editor transactions.
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
		BaseEmitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		// A stage on the base emitter is inherited by the system's copy.
		UE::Niagara::AssetOperations::AddSimulationStage(FVersionedNiagaraEmitter(BaseEmitter.Get(), BaseEmitter->GetExposedVersion().VersionGuid), UNiagaraSimulationStageGeneric::StaticClass(), INDEX_NONE, false);
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		EmitterHandle = System->GetEmitterHandles()[0];
		EmitterData()->SimTarget = ENiagaraSimTarget::GPUComputeSim;
		InheritedStage = Stages()[0];
		Transactions->Reset(NSLOCTEXT("NiagaraEditApiSimulationStagesTests", "FixtureReady", "Simulation stage edit API fixture ready"));
	});

	AfterEach([this]()
	{
		InheritedStage = nullptr;
		System->KillAllActiveCompilations();
		// The shared merge cache must not retain keys for transient fixture emitters after teardown.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		BaseEmitter.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Stages are listed in execution order, added in place, moved and removed, each in one undoable step", [this]()
	{
		UNiagaraSimulationStageBase* Last = Add(INDEX_NONE);
		UNiagaraSimulationStageBase* First = Add(0);
		if (!TestNotNull(TEXT("The appended stage is added"), Last) || !TestNotNull(TEXT("The inserted stage is added"), First))
		{
			return;
		}
		TestEqual(TEXT("Listing matches the emitter's order"), Api()->GetSimulationStages(System.Get(), EmitterHandle), TArray<UNiagaraSimulationStageBase*>({ First, InheritedStage, Last }));
		const int32 QueueLength = Transactions->GetQueueLength();
		TestNotRaised(TEXT("Moving the last stage first"), [this, Last]() { Api()->MoveSimulationStage(Last, 0); });
		TestEqual(TEXT("The moved stage is first"), Stages(), TArray<UNiagaraSimulationStageBase*>({ Last, First, InheritedStage }));
		TestNotRaised(TEXT("Moving the first stage later"), [this, Last]() { Api()->MoveSimulationStage(Last, 2); });
		TestEqual(TEXT("The final index is where it ends up"), Stages(), TArray<UNiagaraSimulationStageBase*>({ First, InheritedStage, Last }));
		TestNotRaised(TEXT("Moving a stage to where it is"), [this, Last]() { Api()->MoveSimulationStage(Last, 2); });
		TestEqual(TEXT("Two moves record two undo entries and a no-op none"), Transactions->GetQueueLength(), QueueLength + 2);
		TestNotRaised(TEXT("Removing"), [this, First]() { Api()->RemoveSimulationStage(First); });
		TestEqual(TEXT("The removed stage is gone"), Stages(), TArray<UNiagaraSimulationStageBase*>({ InheritedStage, Last }));
		TestTrue(TEXT("The removal can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the stage"), Stages(), TArray<UNiagaraSimulationStageBase*>({ First, InheritedStage, Last }));
	});

	It("Undo titles name the emitter and the stage, falling back to the object for an unnamed one", [this]()
	{
		const FString EmitterName = System->GetEmitterHandles()[0].GetName().ToString();
		UNiagaraSimulationStageBase* Stage = Add(INDEX_NONE);
		if (!TestNotNull(TEXT("A stage is added"), Stage))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("The add's title '%s' names the emitter"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Add new simulation stage")) && LastTransactionTitle().Contains(EmitterName));
		Api()->MoveSimulationStage(Stage, 0);
		TestTrue(FString::Printf(TEXT("The move's title '%s' names the emitter and the unnamed stage's object"), *LastTransactionTitle()), LastTransactionTitle().Contains(EmitterName) && LastTransactionTitle().Contains(Stage->GetName()));
		Stage->SimulationStageName = TEXT("Recolor");
		Api()->RemoveSimulationStage(Stage);
		TestTrue(FString::Printf(TEXT("The removal's title '%s' names the stage"), *LastTransactionTitle()), LastTransactionTitle().Contains(TEXT("Delete simulation stage")) && LastTransactionTitle().Contains(TEXT("Recolor")));
	});

	It("Writes that opt out of transacting join the caller's transaction as one undo step", [this]()
	{
		const int32 QueueLength = Transactions->GetQueueLength();
		UNiagaraSimulationStageBase* Stage = nullptr;
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEditApiSimulationStagesTests", "Batch", "Batch"));
			Stage = Api()->AddSimulationStage(System.Get(), EmitterHandle, UNiagaraSimulationStageGeneric::StaticClass(), INDEX_NONE, false);
			if (Stage)
			{
				Api()->MoveSimulationStage(Stage, 0, false);
			}
		}
		if (!TestNotNull(TEXT("A stage is added"), Stage))
		{
			return;
		}
		TestEqual(TEXT("Both writes applied"), Stages(), TArray<UNiagaraSimulationStageBase*>({ Stage, InheritedStage }));
		TestEqual(TEXT("The batch is one undo entry"), Transactions->GetQueueLength(), QueueLength + 1);
		TestTrue(TEXT("Undoing it reverts both"), GEditor->UndoTransaction() && Stages() == TArray<UNiagaraSimulationStageBase*>({ InheritedStage }));
	});

	It("Lightweight and CPU emitters are refused, since neither runs stages", [this]()
	{
		const FNiagaraEmitterHandle LightweightHandle = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->Lightweight->AddLightweightEmitter(System.Get());
		TestRaised(TEXT("Listing a lightweight emitter"), [this, LightweightHandle]() { Api()->GetSimulationStages(System.Get(), LightweightHandle); }, TEXT("is lightweight"));
		TestRaised(TEXT("Adding to a lightweight emitter"), [this, LightweightHandle]() { Api()->AddSimulationStage(System.Get(), LightweightHandle, UNiagaraSimulationStageGeneric::StaticClass()); }, TEXT("is lightweight"));
		EmitterData()->SimTarget = ENiagaraSimTarget::CPUSim;
		const int32 QueueLength = Transactions->GetQueueLength();
		UNiagaraSimulationStageBase* Stage = nullptr;
		TestRaised(TEXT("Adding to a CPU emitter"), [this, &Stage]() { Stage = Add(INDEX_NONE); }, TEXT("switch its Sim Target to GPU Compute Sim"));
		TestNull(TEXT("No stage is returned"), Stage);
		TestEqual(TEXT("No stage is added"), Stages().Num(), 1);
		TestEqual(TEXT("Nothing is recorded"), Transactions->GetQueueLength(), QueueLength);
	});

	It("Bad classes, indices, handles and stages are refused without a change or a transaction", [this]()
	{
		const int32 QueueLength = Transactions->GetQueueLength();
		TestRaised(TEXT("The abstract base class"), [this]() { Api()->AddSimulationStage(System.Get(), EmitterHandle, UNiagaraSimulationStageBase::StaticClass()); }, TEXT("not a concrete simulation stage class"));
		TestRaised(TEXT("An index past the end"), [this]() { Add(3); }, TEXT("has 1 stage, so use 0 to 1"));
		const FNiagaraEmitterHandle UnknownHandle(EmitterHandle.GetInstance());
		TArray<UNiagaraSimulationStageBase*> Listed = { nullptr };
		TestRaised(TEXT("An unknown handle"), [this, &Listed, &UnknownHandle]() { Listed = Api()->GetSimulationStages(System.Get(), UnknownHandle); }, UE::Niagara::EditApi::FormatId(UnknownHandle.GetId()));
		TestTrue(TEXT("An unknown handle lists nothing"), Listed.IsEmpty());
		TestRaised(TEXT("A null system"), [this]() { Api()->GetSimulationStages(nullptr, EmitterHandle); }, TEXT("null"));
		TestRaised(TEXT("A null stage"), [this]() { Api()->RemoveSimulationStage(nullptr); }, TEXT("null"));
		TestRaised(TEXT("Moving out of range"), [this]() { Api()->MoveSimulationStage(InheritedStage, 5); }, TEXT("out of range"));
		TestEqual(TEXT("Refusals record nothing"), Transactions->GetQueueLength(), QueueLength);
		TestEqual(TEXT("Refusals change nothing"), Stages(), TArray<UNiagaraSimulationStageBase*>({ InheritedStage }));
	});

	It("Inherited stages and removed stages are refused, naming an unnamed stage by its object", [this]()
	{
		TestRaised(TEXT("Removing an inherited stage"), [this]() { Api()->RemoveSimulationStage(InheritedStage); }, TEXT("can only be removed there"));
		UNiagaraSimulationStageBase* Local = Add(INDEX_NONE);
		if (!TestNotNull(TEXT("A local stage is added"), Local))
		{
			return;
		}
		TestRaised(TEXT("Moving an inherited stage"), [this]() { Api()->MoveSimulationStage(InheritedStage, 1); }, TEXT("can only be moved there"));
		Api()->RemoveSimulationStage(Local);
		TestRaised(TEXT("Removing a removed stage"), [Local]() { Api()->RemoveSimulationStage(Local); }, Local->GetName());
		TestRaised(TEXT("Moving a removed stage"), [Local]() { Api()->MoveSimulationStage(Local, 0); }, TEXT("no longer one of its emitter's stages"));
	});

	It("The subsystem's simulation stages area is Python callable only, and every write can join a caller's transaction", [this]()
	{
		static const FName NAME_PythonCallable(TEXT("PythonCallable"));
		static const FName NAME_AICallable(TEXT("AICallable"));
		static const FName NAME_ShouldTransact(TEXT("bShouldTransact"));
		TestNotNull(TEXT("The subsystem holds the area"), Api());
		int32 NumFunctions = 0;
		for (TFieldIterator<UFunction> FunctionIt(UNiagaraEditApiSimulationStages::StaticClass(), EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
		{
			const UFunction* Function = *FunctionIt;
			++NumFunctions;
			TestTrue(FString::Printf(TEXT("%s is PythonCallable"), *Function->GetName()), Function->HasMetaData(NAME_PythonCallable));
			TestFalse(FString::Printf(TEXT("%s is not BlueprintCallable"), *Function->GetName()), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
			TestFalse(FString::Printf(TEXT("%s is not AICallable"), *Function->GetName()), Function->HasMetaData(NAME_AICallable));
			if (!Function->HasAnyFunctionFlags(FUNC_Const))
			{
				TestNotNull(FString::Printf(TEXT("%s takes bShouldTransact"), *Function->GetName()), Function->FindPropertyByName(NAME_ShouldTransact));
			}
		}
		TestEqual(TEXT("The area exposes its four calls"), NumFunctions, 4);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
