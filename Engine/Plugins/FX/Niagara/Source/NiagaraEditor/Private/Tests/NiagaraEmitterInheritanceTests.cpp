// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraEmitterInheritanceTests.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterInheritanceTestFixture.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraEmitterInheritanceTestsPrivate
{
	/** Expected per-stack diff counts; each comes from the fixture edits that a test applies. */
	struct FExpectedStackDiff
	{
		int32 RemovedModules = 0;
		int32 AddedModules = 0;
		int32 MovedModules = 0;
		int32 RemovedOverrides = 0;
		int32 AddedOverrides = 0;
		int32 ModifiedOverrides = 0;
	};
}

BEGIN_DEFINE_SPEC(FNiagaraEmitterInheritanceSpec, "Niagara.Editor.Inheritance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<UE::Niagara::EmitterInheritanceTest::FFixture> Fixture;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;

	void TestStackDiff(const TCHAR* StackName, const FNiagaraScriptStackDiffResults& Diff, const NiagaraEmitterInheritanceTestsPrivate::FExpectedStackDiff& Expected)
	{
		TestTrue(FString::Printf(TEXT("%s: the stack diff is valid"), StackName), Diff.IsValid());
		TestEqual(FString::Printf(TEXT("%s: removed module count"), StackName), Diff.RemovedBaseModules.Num(), Expected.RemovedModules);
		TestEqual(FString::Printf(TEXT("%s: added module count"), StackName), Diff.AddedOtherModules.Num(), Expected.AddedModules);
		TestEqual(FString::Printf(TEXT("%s: moved module count (base side)"), StackName), Diff.MovedBaseModules.Num(), Expected.MovedModules);
		TestEqual(FString::Printf(TEXT("%s: moved module count (other side)"), StackName), Diff.MovedOtherModules.Num(), Expected.MovedModules);
		TestEqual(FString::Printf(TEXT("%s: removed input override count"), StackName), Diff.RemovedBaseInputOverrides.Num(), Expected.RemovedOverrides);
		TestEqual(FString::Printf(TEXT("%s: added input override count"), StackName), Diff.AddedOtherInputOverrides.Num(), Expected.AddedOverrides);
		TestEqual(FString::Printf(TEXT("%s: modified input override count"), StackName), Diff.ModifiedOtherInputOverrides.Num(), Expected.ModifiedOverrides);
		TestEqual(FString::Printf(TEXT("%s: modified base input override count"), StackName), Diff.ModifiedBaseInputOverrides.Num(), Expected.ModifiedOverrides);
		TestTrue(FString::Printf(TEXT("%s: no unexpected version, enable or usage changes"), StackName), Diff.ChangedVersionBaseModules.IsEmpty() && Diff.ChangedVersionOtherModules.IsEmpty() && Diff.EnabledChangedBaseModules.IsEmpty() && Diff.EnabledChangedOtherModules.IsEmpty() && !Diff.ChangedBaseUsage.IsSet() && !Diff.ChangedOtherUsage.IsSet());
	}

	void TestStackDiffEmpty(const TCHAR* StackName, const FNiagaraScriptStackDiffResults& Diff)
	{
		TestStackDiff(StackName, Diff, NiagaraEmitterInheritanceTestsPrivate::FExpectedStackDiff());
		TestTrue(FString::Printf(TEXT("%s: the stack diff is empty"), StackName), Diff.IsEmpty());
	}

	/**
	 * Modules added on both sides have different node ids, so a diff reports them as removed and added. Each removed and added pair
	 * must still be the same module at the same stack index with the same inputs.
	 */
	void TestModuleListsMatch(const TCHAR* StackName, const TArray<TSharedRef<FNiagaraStackFunctionMergeAdapter>>& ModulesA, const TArray<TSharedRef<FNiagaraStackFunctionMergeAdapter>>& ModulesB)
	{
		if (TestEqual(FString::Printf(TEXT("%s: the merged and expected added module lists have the same length"), StackName), ModulesA.Num(), ModulesB.Num()) == false)
		{
			return;
		}
		for (int32 Index = 0; Index < ModulesA.Num(); ++Index)
		{
			const TSharedRef<FNiagaraStackFunctionMergeAdapter>& ModuleA = ModulesA[Index];
			const TSharedRef<FNiagaraStackFunctionMergeAdapter>& ModuleB = ModulesB[Index];
			TestEqual(FString::Printf(TEXT("%s: added module %d is at the expected stack index"), StackName, Index), ModuleA->GetStackIndex(), ModuleB->GetStackIndex());

			const UNiagaraNodeAssignment* AssignmentA = Cast<UNiagaraNodeAssignment>(ModuleA->GetFunctionCallNode());
			const UNiagaraNodeAssignment* AssignmentB = Cast<UNiagaraNodeAssignment>(ModuleB->GetFunctionCallNode());
			if (TestTrue(FString::Printf(TEXT("%s: added module %d has the expected node type"), StackName, Index), (AssignmentA != nullptr) == (AssignmentB != nullptr)) == false)
			{
				continue;
			}
			if (AssignmentA != nullptr && AssignmentB != nullptr)
			{
				// Assignment modules generate their script from their targets, so the targets identify the module.
				TestTrue(FString::Printf(TEXT("%s: added module %d assigns the expected targets"), StackName, Index), AssignmentA->GetAssignmentTargets() == AssignmentB->GetAssignmentTargets());
				TestTrue(FString::Printf(TEXT("%s: added module %d has the expected assignment defaults"), StackName, Index), AssignmentA->GetAssignmentDefaults() == AssignmentB->GetAssignmentDefaults());
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: added module %d calls the expected script"), StackName, Index), ModuleA->GetFunctionCallNode()->FunctionScript == ModuleB->GetFunctionCallNode()->FunctionScript);
			}

			FNiagaraScriptStackDiffResults InputDiff;
			FNiagaraScriptMergeManager::Get()->DiffFunctionInputs(ModuleA, ModuleB, InputDiff);
			TestTrue(FString::Printf(TEXT("%s: added module %d has the expected inputs"), StackName, Index),
				InputDiff.RemovedBaseInputOverrides.Num() == 0 && InputDiff.AddedOtherInputOverrides.Num() == 0 && InputDiff.ModifiedOtherInputOverrides.Num() == 0);
		}
	}

	FNiagaraEmitterDiffResults Diff(UNiagaraEmitter* Base, UNiagaraEmitter* Other)
	{
		using namespace UE::Niagara::EmitterInheritanceTest;
		FNiagaraEmitterDiffResults Results = FNiagaraScriptMergeManager::Get()->DiffEmitters(FFixture::Versioned(Base), FFixture::Versioned(Other));
		TestTrue(FString::Printf(TEXT("The emitter diff is valid: %s"), *Results.GetErrorMessagesString()), Results.IsValid());
		TestTrue(TEXT("The emitter diff has no property or scratch-pad changes"), Results.DifferentEmitterProperties.IsEmpty() && !Results.bScratchPadModified);
		TestTrue(TEXT("The emitter diff has no event-handler changes"), Results.RemovedBaseEventHandlers.IsEmpty() && Results.AddedOtherEventHandlers.IsEmpty() && Results.ModifiedEventHandlers.IsEmpty());
		TestTrue(TEXT("The emitter diff has no simulation-stage changes"), Results.RemovedBaseSimulationStages.IsEmpty() && Results.AddedOtherSimulationStages.IsEmpty() && Results.ModifiedSimulationStages.IsEmpty());
		TestTrue(TEXT("The emitter diff has no renderer changes"), Results.RemovedBaseRenderers.IsEmpty() && Results.AddedOtherRenderers.IsEmpty() && Results.ModifiedBaseRenderers.IsEmpty() && Results.ModifiedOtherRenderers.IsEmpty());
		TestTrue(TEXT("The emitter diff has no editor presentation changes"), Results.AddedSummaryEntriesInOther.IsEmpty() && Results.AddedSummarySectionsInOther.IsEmpty() && Results.ModifiedStackEntryDisplayNames.IsEmpty() && Results.AddedOrModifiedStackNotesInOther.IsEmpty());
		return Results;
	}

	/** Merges the parent's changes into the instance and returns the merged copy, or null if the merge did not apply differences. */
	UNiagaraEmitter* Merge(UNiagaraEmitter* Parent, UNiagaraEmitter* ParentAtLastMerge, UNiagaraEmitter* Instance)
	{
		using namespace UE::Niagara::EmitterInheritanceTest;
		INiagaraMergeManager::FMergeEmitterResults Results = FNiagaraScriptMergeManager::Get()->MergeEmitter(FFixture::Versioned(Parent), FFixture::Versioned(ParentAtLastMerge), FFixture::Versioned(Instance));
		Fixture->Track(Results.MergedInstance);
		const bool bApplied = TestTrue(FString::Printf(TEXT("The merge applies the differences: %s"), *Results.GetErrorMessagesString()),
			Results.MergeResult == INiagaraMergeManager::EMergeEmitterResult::SucceededDifferencesApplied);
		TestTrue(TEXT("The merge reports a modified graph"), Results.bModifiedGraph);
		return bApplied && TestNotNull(TEXT("The merge returns the merged instance"), Results.MergedInstance) ? Results.MergedInstance : nullptr;
	}
END_DEFINE_SPEC(FNiagaraEmitterInheritanceSpec)

void FNiagaraEmitterInheritanceSpec::Define()
{
	using namespace UE::Niagara::EmitterInheritanceTest;
	using NiagaraEmitterInheritanceTestsPrivate::FExpectedStackDiff;

	BeforeEach([this]()
	{
		// Graph edits open transactions; a private buffer keeps them out of the editor's undo history.
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
		// The merge adapter cache is keyed by emitter; fixture emitters from another test must not be found in it.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		Fixture = MakeUnique<FFixture>(*this);
	});

	AfterEach([this]()
	{
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		Fixture.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Create Emitter Merge Adapter", [this]()
	{
		// The merge adapter mirrors each stack in order and classifies every input override, since diffs and merges read only the adapter.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		const TOptional<FFixture::FLocalValueStringOverride> LocalString = Base != nullptr ? Fixture->ApplyLocalValueStringOverride(*Base) : TOptional<FFixture::FLocalValueStringOverride>();
		if (Fixture->IsValid() == false || LocalString.IsSet() == false)
		{
			return;
		}
		const FNiagaraEmitterMergeAdapter Adapter(FFixture::Versioned(Base));
		if (!TestTrue(TEXT("Every script stack adapter is valid"), Adapter.GetEmitterSpawnStack().IsValid() && Adapter.GetEmitterUpdateStack().IsValid() && Adapter.GetParticleSpawnStack().IsValid() && Adapter.GetParticleUpdateStack().IsValid()))
		{
			return;
		}
		TestEqual(TEXT("Emitter Spawn module count"), Adapter.GetEmitterSpawnStack()->GetModuleFunctions().Num(), BaseEmitterSpawnModuleCount);
		TestEqual(TEXT("Particle Spawn module count"), Adapter.GetParticleSpawnStack()->GetModuleFunctions().Num(), BaseParticleSpawnModuleCount);
		TestEqual(TEXT("Particle Update module count"), Adapter.GetParticleUpdateStack()->GetModuleFunctions().Num(), BaseParticleUpdateModuleCount);
		const TArray<TSharedRef<FNiagaraStackFunctionMergeAdapter>>& EmitterUpdate = Adapter.GetEmitterUpdateStack()->GetModuleFunctions();
		if (!TestEqual(TEXT("Emitter Update module count"), EmitterUpdate.Num(), BaseEmitterUpdateModuleCount))
		{
			return;
		}

		// Module identity and order.
		TestTrue(TEXT("Emitter Update module 0 calls EmitterState"), EmitterUpdate[0]->GetFunctionCallNode()->FunctionScript == LoadObject<UNiagaraScript>(nullptr, EmitterStatePath));
		TestTrue(TEXT("Emitter Update module 1 calls SpawnRate"), EmitterUpdate[1]->GetFunctionCallNode()->FunctionScript == LoadObject<UNiagaraScript>(nullptr, SpawnRatePath));
		const FGuid SpawnIds[] = { Fixture->GetIds().SpawnA, Fixture->GetIds().SpawnB, Fixture->GetIds().SpawnC, Fixture->GetIds().SpawnD, Fixture->GetIds().SpawnE };
		const TArray<TSharedRef<FNiagaraStackFunctionMergeAdapter>>& ParticleSpawn = Adapter.GetParticleSpawnStack()->GetModuleFunctions();
		for (int32 Index = 0; Index < ParticleSpawn.Num() && Index < UE_ARRAY_COUNT(SpawnIds); ++Index)
		{
			TestTrue(FString::Printf(TEXT("Particle Spawn module %d is the module added at that position"), Index), ParticleSpawn[Index]->GetFunctionCallNode()->NodeGuid == SpawnIds[Index]);
			TestEqual(FString::Printf(TEXT("Particle Spawn module %d reports its stack index"), Index), ParticleSpawn[Index]->GetStackIndex(), Index);
		}

		// A float local value is a rapid iteration parameter, not an override pin. A bool or enum local value is the override pin's
		// default string; a merge that loses it would reset the child's value to the module default.
		const TArray<TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>>& EmitterStateOverrides = EmitterUpdate[0]->GetInputOverrides();
		if (TestEqual(TEXT("EmitterState has two input overrides (Loop Duration and the local value string input)"), EmitterStateOverrides.Num(), 2))
		{
			const TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>* LoopDuration = EmitterStateOverrides.FindByPredicate(
				[](const TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>& Override) { return Override->GetInputName() == TEXT("Loop Duration"); });
			if (TestNotNull(TEXT("EmitterState has a Loop Duration override"), LoopDuration))
			{
				TestTrue(TEXT("Loop Duration override is a rapid iteration local value"), (*LoopDuration)->GetLocalValueRapidIterationParameter().IsSet());
				TestNull(TEXT("Loop Duration override has no override pin"), (*LoopDuration)->GetOverridePin());
				TestFalse(TEXT("Loop Duration override has no local value string"), (*LoopDuration)->GetLocalValueString().IsSet());
			}

			const FString LocalStringInputName = LocalString->InputName;
			AddInfo(FString::Printf(TEXT("Local value string override: %s = '%s'"), *LocalStringInputName, *LocalString->Value));
			const TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>* LocalStringOverride = EmitterStateOverrides.FindByPredicate(
				[&LocalStringInputName](const TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>& Override) { return Override->GetInputName() == LocalStringInputName; });
			if (TestNotNull(FString::Printf(TEXT("EmitterState has an override for %s"), *LocalStringInputName), LocalStringOverride))
			{
				const TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>& Override = *LocalStringOverride;
				TestNotNull(TEXT("Local value string override has an override pin"), Override->GetOverridePin());
				if (TestTrue(TEXT("Local value string override is classified as a local value string"), Override->GetLocalValueString().IsSet()))
				{
					TestEqual(TEXT("Local value string override keeps the authored value"), Override->GetLocalValueString().GetValue(), LocalString->Value);
				}
				TestFalse(TEXT("Local value string override has no rapid iteration local value"), Override->GetLocalValueRapidIterationParameter().IsSet());
				TestFalse(TEXT("Local value string override has no linked value"), Override->GetLinkedValueData().IsSet());
				TestNull(TEXT("Local value string override has no data interface value"), Override->GetDataInterfaceValue());
				TestFalse(TEXT("Local value string override is not a dynamic input"), Override->GetDynamicValueFunction().IsValid());
			}
		}

		// A dynamic input is an override pin linked to a function call, with the nested function's own overrides.
		const TArray<TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>>& SpawnRateOverrides = EmitterUpdate[1]->GetInputOverrides();
		if (TestEqual(TEXT("SpawnRate has one input override"), SpawnRateOverrides.Num(), 1))
		{
			const TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>& Override = SpawnRateOverrides[0];
			TestNotNull(TEXT("SpawnRate override has an override pin"), Override->GetOverridePin());
			TestNotNull(TEXT("SpawnRate override has an override node"), Override->GetOverrideNode());
			TestFalse(TEXT("SpawnRate override has no local value string"), Override->GetLocalValueString().IsSet());
			TestFalse(TEXT("SpawnRate override has no rapid iteration local value"), Override->GetLocalValueRapidIterationParameter().IsSet());
			TestFalse(TEXT("SpawnRate override has no linked value"), Override->GetLinkedValueData().IsSet());
			TestNull(TEXT("SpawnRate override has no data interface value"), Override->GetDataInterfaceValue());
			const TSharedPtr<FNiagaraStackFunctionMergeAdapter> DynamicInput = Override->GetDynamicValueFunction();
			if (TestTrue(TEXT("SpawnRate override is a dynamic input"), DynamicInput.IsValid()))
			{
				TestTrue(TEXT("SpawnRate dynamic input calls UniformRangedFloat"), DynamicInput->GetFunctionCallNode()->FunctionScript == LoadObject<UNiagaraScript>(nullptr, UniformRangedFloatPath));
				TestEqual(TEXT("SpawnRate dynamic input has two overrides (Minimum, Maximum)"), DynamicInput->GetInputOverrides().Num(), 2);
			}
		}

		const TArray<TSharedRef<FNiagaraStackFunctionMergeAdapter>>& ParticleUpdate = Adapter.GetParticleUpdateStack()->GetModuleFunctions();
		if (ParticleSpawn.Num() == BaseParticleSpawnModuleCount && ParticleUpdate.Num() == BaseParticleUpdateModuleCount)
		{
			TestEqual(TEXT("Particle Spawn module 4 has no overrides"), ParticleSpawn[4]->GetInputOverrides().Num(), 0);
			TestEqual(TEXT("Particle Update module 2 has no overrides"), ParticleUpdate[2]->GetInputOverrides().Num(), 0);

			// A linked value names the parameter it reads.
			const TArray<TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>>& LinkedOverrides = ParticleUpdate[0]->GetInputOverrides();
			if (TestEqual(TEXT("Particle Update module 0 has one override"), LinkedOverrides.Num(), 1))
			{
				const TOptional<FNiagaraStackLinkedValueData> Linked = LinkedOverrides[0]->GetLinkedValueData();
				if (TestTrue(TEXT("Particle Update module 0 override is a linked value"), Linked.IsSet()))
				{
					TestEqual(TEXT("Particle Update module 0 links Emitter.InheritanceLinkA"), Linked->LinkedParameterValue.GetName(), FName("Emitter.InheritanceLinkA"));
				}
				TestFalse(TEXT("Particle Update module 0 override is not a dynamic input"), LinkedOverrides[0]->GetDynamicValueFunction().IsValid());
			}

			// A data interface value is classified on the nested dynamic input's override.
			const TArray<TSharedRef<FNiagaraStackFunctionInputOverrideMergeAdapter>>& CurveOverrides = ParticleUpdate[1]->GetInputOverrides();
			if (TestEqual(TEXT("Particle Update module 1 has one override"), CurveOverrides.Num(), 1))
			{
				const TSharedPtr<FNiagaraStackFunctionMergeAdapter> FloatFromCurve = CurveOverrides[0]->GetDynamicValueFunction();
				if (TestTrue(TEXT("Particle Update module 1 override is a dynamic input"), FloatFromCurve.IsValid()) &&
					TestEqual(TEXT("FloatFromCurve has one override"), FloatFromCurve->GetInputOverrides().Num(), 1))
				{
					TestTrue(TEXT("FloatFromCurve override is a curve data interface value"), Cast<UNiagaraDataInterfaceCurve>(FloatFromCurve->GetInputOverrides()[0]->GetDataInterfaceValue()) != nullptr);
				}
			}
		}
	});

	It("Diff same emitters", [this]()
	{
		// A diff against an exact copy reports nothing; anything else would make every unchanged child look edited.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* Copy = Fixture->Duplicate(*Base);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		const FNiagaraEmitterDiffResults Results = Diff(Base, Copy);
		TestStackDiffEmpty(TEXT("Emitter Spawn"), Results.EmitterSpawnDiffResults);
		TestStackDiffEmpty(TEXT("Emitter Update"), Results.EmitterUpdateDiffResults);
		TestStackDiffEmpty(TEXT("Particle Spawn"), Results.ParticleSpawnDiffResults);
		TestStackDiffEmpty(TEXT("Particle Update"), Results.ParticleUpdateDiffResults);
	});

	It("Diff emitters with added modules", [this]()
	{
		// Added modules are reported per stack; base modules that an insertion shifts are reported as moved.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* Added = Fixture->Duplicate(*Base);
		Fixture->ApplyAddedModules(*Added);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		const FNiagaraEmitterDiffResults Results = Diff(Base, Added);
		TestStackDiff(TEXT("Emitter Spawn"), Results.EmitterSpawnDiffResults, { .AddedModules = 1 });
		TestStackDiff(TEXT("Emitter Update"), Results.EmitterUpdateDiffResults, { .AddedModules = 2 });
		TestStackDiff(TEXT("Particle Spawn"), Results.ParticleSpawnDiffResults, { .AddedModules = 3 });
		// The insert before Update E shifts Update E and F; the three appended modules shift nothing.
		TestStackDiff(TEXT("Particle Update"), Results.ParticleUpdateDiffResults, { .AddedModules = 4, .MovedModules = 2 });
	});

	It("Diff emitters with removed modules", [this]()
	{
		// Removed modules are reported per stack and untouched stacks stay empty.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* Removed = Fixture->Duplicate(*Base);
		Fixture->ApplyRemovedModules(*Removed);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		const FNiagaraEmitterDiffResults Results = Diff(Base, Removed);
		TestStackDiffEmpty(TEXT("Emitter Spawn"), Results.EmitterSpawnDiffResults);
		TestStackDiff(TEXT("Emitter Update"), Results.EmitterUpdateDiffResults, { .RemovedModules = 1 });
		TestStackDiffEmpty(TEXT("Particle Spawn"), Results.ParticleSpawnDiffResults);
		TestStackDiff(TEXT("Particle Update"), Results.ParticleUpdateDiffResults, { .RemovedModules = 2 });
	});

	It("Diff emitters with moved modules", [this]()
	{
		// Moves are reported as base and other pairs, sorted by base index, including modules that only shifted.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* Moved = Fixture->Duplicate(*Base);
		Fixture->ApplyMovedModules(*Moved);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		const FNiagaraEmitterDiffResults Results = Diff(Base, Moved);
		TestStackDiffEmpty(TEXT("Emitter Spawn"), Results.EmitterSpawnDiffResults);
		TestStackDiffEmpty(TEXT("Particle Spawn"), Results.ParticleSpawnDiffResults);

		auto TestMovedPairs = [this](const TCHAR* StackName, const FNiagaraScriptStackDiffResults& StackDiff, const TArray<TPair<int32, int32>>& ExpectedPairs)
		{
			TestStackDiff(StackName, StackDiff, { .MovedModules = ExpectedPairs.Num() });
			if (StackDiff.MovedBaseModules.Num() != ExpectedPairs.Num() || StackDiff.MovedOtherModules.Num() != ExpectedPairs.Num())
			{
				return;
			}
			for (int32 Index = 0; Index < ExpectedPairs.Num(); ++Index)
			{
				TestEqual(FString::Printf(TEXT("%s: moved pair %d base index"), StackName, Index), StackDiff.MovedBaseModules[Index]->GetStackIndex(), ExpectedPairs[Index].Key);
				TestEqual(FString::Printf(TEXT("%s: moved pair %d other index"), StackName, Index), StackDiff.MovedOtherModules[Index]->GetStackIndex(), ExpectedPairs[Index].Value);
			}
		};
		// EmitterState, SpawnRate -> SpawnRate, EmitterState.
		TestMovedPairs(TEXT("Emitter Update"), Results.EmitterUpdateDiffResults, { { 0, 1 }, { 1, 0 } });
		// A B C D E F -> C B A F D E: A 0->2, C 2->0, D 3->4, E 4->5, F 5->3; B keeps index 1.
		TestMovedPairs(TEXT("Particle Update"), Results.ParticleUpdateDiffResults, { { 0, 2 }, { 2, 0 }, { 3, 4 }, { 4, 5 }, { 5, 3 } });
	});

	It("Diff emitters with changed input overrides", [this]()
	{
		// Override changes are classified as removed (reset to default), added (newly overridden) or modified (any change of value or kind).
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* Changed = Fixture->Duplicate(*Base);
		Fixture->ApplyChangedInputs(*Changed);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		const FNiagaraEmitterDiffResults Results = Diff(Base, Changed);
		TestStackDiffEmpty(TEXT("Emitter Spawn"), Results.EmitterSpawnDiffResults);
		// Loop Duration reset to default; Loop Delay newly set.
		TestStackDiff(TEXT("Emitter Update"), Results.EmitterUpdateDiffResults, { .RemovedOverrides = 1, .AddedOverrides = 1 });
		// A local value changed; B switched dynamic input; C dynamic input to local value; D local value to dynamic input.
		TestStackDiff(TEXT("Particle Spawn"), Results.ParticleSpawnDiffResults, { .ModifiedOverrides = 4 });
		// A linked to another parameter; B's curve data interface changed.
		TestStackDiff(TEXT("Particle Update"), Results.ParticleUpdateDiffResults, { .ModifiedOverrides = 2 });
	});

	It("Merge emitter with changed input overrides", [this]()
	{
		// Merging parent changes into a child keeps the child's override edits and applies the parent's other edits.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* NewSource = Fixture->Duplicate(*Base);
		Fixture->ApplyNewSourceChanges(*NewSource);
		UNiagaraEmitter* Instance = Fixture->Duplicate(*Base);
		Fixture->ApplyChangedInputs(*Instance);
		// The expected result is the new parent with the child's edits applied again; the parent's own modules keep their node ids.
		UNiagaraEmitter* Expected = Fixture->Duplicate(*NewSource);
		Fixture->ApplyChangedInputs(*Expected);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		if (UNiagaraEmitter* Merged = Merge(NewSource, Base, Instance))
		{
			const FNiagaraEmitterDiffResults Results = Diff(Merged, Expected);
			TestStackDiffEmpty(TEXT("Merged vs expected, Emitter Spawn"), Results.EmitterSpawnDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Emitter Update"), Results.EmitterUpdateDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Particle Spawn"), Results.ParticleSpawnDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Particle Update"), Results.ParticleUpdateDiffResults);
		}
	});

	It("Merge emitter with removed modules", [this]()
	{
		// Modules the child removed stay removed after merging parent changes.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* NewSource = Fixture->Duplicate(*Base);
		Fixture->ApplyNewSourceChanges(*NewSource);
		UNiagaraEmitter* Instance = Fixture->Duplicate(*Base);
		Fixture->ApplyRemovedModules(*Instance);
		// The expected result is the new parent with the child's edits applied again; the parent's own modules keep their node ids.
		UNiagaraEmitter* Expected = Fixture->Duplicate(*NewSource);
		Fixture->ApplyRemovedModules(*Expected);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		if (UNiagaraEmitter* Merged = Merge(NewSource, Base, Instance))
		{
			const FNiagaraEmitterDiffResults Results = Diff(Merged, Expected);
			TestStackDiffEmpty(TEXT("Merged vs expected, Emitter Spawn"), Results.EmitterSpawnDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Emitter Update"), Results.EmitterUpdateDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Particle Spawn"), Results.ParticleSpawnDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Particle Update"), Results.ParticleUpdateDiffResults);
		}
	});

	It("Merge emitter with added modules", [this]()
	{
		// Modules the child added survive the merge at their index with the same targets and inputs. They have different node ids from
		// the independently added expected modules, so each stack diff lists them once as removed and once as added.
		UNiagaraEmitter* Base = Fixture->CreateBase();
		UNiagaraEmitter* NewSource = Fixture->Duplicate(*Base);
		Fixture->ApplyNewSourceChanges(*NewSource);
		UNiagaraEmitter* Instance = Fixture->Duplicate(*Base);
		Fixture->ApplyAddedModules(*Instance);
		// The expected result is the new parent with the child's edits applied again; the parent's own modules keep their node ids.
		UNiagaraEmitter* Expected = Fixture->Duplicate(*NewSource);
		Fixture->ApplyAddedModules(*Expected);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		if (UNiagaraEmitter* Merged = Merge(NewSource, Base, Instance))
		{
			const FNiagaraEmitterDiffResults Results = Diff(Merged, Expected);
			TestStackDiff(TEXT("Merged vs expected, Emitter Spawn"), Results.EmitterSpawnDiffResults, { .RemovedModules = 1, .AddedModules = 1 });
			TestModuleListsMatch(TEXT("Merged vs expected, Emitter Spawn"), Results.EmitterSpawnDiffResults.RemovedBaseModules, Results.EmitterSpawnDiffResults.AddedOtherModules);
			TestStackDiff(TEXT("Merged vs expected, Emitter Update"), Results.EmitterUpdateDiffResults, { .RemovedModules = 2, .AddedModules = 2 });
			TestModuleListsMatch(TEXT("Merged vs expected, Emitter Update"), Results.EmitterUpdateDiffResults.RemovedBaseModules, Results.EmitterUpdateDiffResults.AddedOtherModules);
			TestStackDiff(TEXT("Merged vs expected, Particle Spawn"), Results.ParticleSpawnDiffResults, { .RemovedModules = 3, .AddedModules = 3 });
			TestModuleListsMatch(TEXT("Merged vs expected, Particle Spawn"), Results.ParticleSpawnDiffResults.RemovedBaseModules, Results.ParticleSpawnDiffResults.AddedOtherModules);
			TestStackDiff(TEXT("Merged vs expected, Particle Update"), Results.ParticleUpdateDiffResults, { .RemovedModules = 4, .AddedModules = 4 });
			TestModuleListsMatch(TEXT("Merged vs expected, Particle Update"), Results.ParticleUpdateDiffResults.RemovedBaseModules, Results.ParticleUpdateDiffResults.AddedOtherModules);
		}
	});

	It("Merge Emitter With Modified Duplicate Dynamic Inptus", [this]()
	{
		// One module uses the same dynamic input script on two inputs and the child changes each; the merge keeps each value on its own input.
		UNiagaraEmitter* Base = Fixture->CreateBase(true);
		UNiagaraEmitter* NewSource = Fixture->Duplicate(*Base);
		Fixture->ApplyNewSourceChanges(*NewSource);
		UNiagaraEmitter* Instance = Fixture->Duplicate(*Base);
		Fixture->ApplyDuplicateDynamicInputChanges(*Instance);
		// The expected result is the new parent with the child's edits applied again; the parent's own modules keep their node ids.
		UNiagaraEmitter* Expected = Fixture->Duplicate(*NewSource);
		Fixture->ApplyDuplicateDynamicInputChanges(*Expected);
		if (Fixture->IsValid() == false)
		{
			return;
		}
		if (UNiagaraEmitter* Merged = Merge(NewSource, Base, Instance))
		{
			const FNiagaraEmitterDiffResults Results = Diff(Merged, Expected);
			TestStackDiffEmpty(TEXT("Merged vs expected, Emitter Spawn"), Results.EmitterSpawnDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Emitter Update"), Results.EmitterUpdateDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Particle Spawn"), Results.ParticleSpawnDiffResults);
			TestStackDiffEmpty(TEXT("Merged vs expected, Particle Update"), Results.ParticleUpdateDiffResults);

			const FGuid ModuleId = Fixture->GetIds().UpdateDuplicateDynamicInputs;
			const TOptional<float> MinimumA = Fixture->GetNestedLocalValue(*Merged, ENiagaraScriptUsage::ParticleUpdateScript, ModuleId, TEXT("Particles.InheritanceDuplicateA"), TEXT("Minimum"));
			const TOptional<float> MinimumB = Fixture->GetNestedLocalValue(*Merged, ENiagaraScriptUsage::ParticleUpdateScript, ModuleId, TEXT("Particles.InheritanceDuplicateB"), TEXT("Minimum"));
			TestEqual(TEXT("The merged first input keeps the child's Minimum"), MinimumA.Get(-1.0f), InstanceDuplicateMinimumA);
			TestEqual(TEXT("The merged second input keeps the child's Minimum"), MinimumB.Get(-1.0f), InstanceDuplicateMinimumB);
		}
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
