// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UObjectGlobals.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraCompileHash.h"
#include "NiagaraCompileHashVisitor.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "NiagaraTypes.h"
#include "ShaderCompilerCore.h"
#include "Tests/NiagaraCompileIdTestTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

/**
 * Compile ids key the DDC entries of compiled Niagara scripts. A semantic graph edit must change them, or stale compiled
 * data is used after the edit; a cosmetic edit or a different container insertion order must not, or the same asset gets
 * different keys between edits and between processes and cooks stop being deterministic.
 */
BEGIN_DEFINE_SPEC(FNiagaraCompileIdSpec, "Niagara.Editor.Compilation.CompileId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraScript> ModuleScript;
	UNiagaraGraph* Graph = nullptr;
	UNiagaraNodeParameterMapSet* SetNode = nullptr;
	UEdGraphPin* ValuePin = nullptr;

	/** RebuildCachedCompileIds does nothing when the process cannot compile shaders, so nothing can be checked. */
	bool SkipWithoutShaderCompiling()
	{
		if (!AllowShaderCompiling())
		{
			AddInfo(TEXT("Skipped: RebuildCachedCompileIds does nothing without shader compiling."));
			return true;
		}
		return false;
	}

	FNiagaraCompileHash RebuildAndGetModuleHash() const
	{
		Graph->RebuildCachedCompileIds();
		return Graph->GetCompileDataHash(ENiagaraScriptUsage::Module, FGuid());
	}

	static FNiagaraCompileHash HashMapData(const FNiagaraCompileIdTestMapData& Data)
	{
		FNiagaraCompileHash::FHashBuilder HashBuilder;
		FNiagaraCompileHashVisitor Visitor(HashBuilder);
		Visitor.AddDebugInfo();
		FNiagaraEditorUtilities::NestedPropertiesAppendCompileHash(&Data, FNiagaraCompileIdTestMapData::StaticStruct(), EFieldIteratorFlags::IncludeSuper, TEXT("Data"), &Visitor);
		return FNiagaraCompileHash(HashBuilder);
	}

	/** An emitter made like a new editor emitter, in a system, as the VM compilation id reads both the emitter and its owning system. */
	TStrongObjectPtr<UNiagaraSystem> VMSystem;
	FVersionedNiagaraEmitter VMEmitter;

	bool BuildVMFixture()
	{
		UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter, true);
		VMSystem.Reset(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
		UNiagaraSystemFactoryNew::InitializeSystem(VMSystem.Get(), true);
		FNiagaraEditorUtilities::AddEmitterToSystem(*VMSystem, *Emitter, Emitter->GetExposedVersion().VersionGuid);
		if (!TestEqual(TEXT("The VM id fixture system has one emitter"), VMSystem->GetEmitterHandles().Num(), 1))
		{
			return false;
		}
		VMEmitter = VMSystem->GetEmitterHandle(0).GetInstance();
		return TestNotNull(TEXT("The VM id fixture emitter has a particle update script"), GetParticleUpdateScript())
			&& TestNotNull(TEXT("The VM id fixture emitter has a particle update output node"), GetParticleUpdateOutput());
	}

	UNiagaraScript* GetParticleUpdateScript() const
	{
		FVersionedNiagaraEmitterData* EmitterData = VMEmitter.GetEmitterData();
		return EmitterData != nullptr ? EmitterData->GetScript(ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
	}

	UNiagaraNodeOutput* GetParticleUpdateOutput() const
	{
		FVersionedNiagaraEmitterData* EmitterData = VMEmitter.GetEmitterData();
		UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
		return Source != nullptr ? Source->NodeGraph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript) : nullptr;
	}

	FNiagaraVMExecutableDataId ComputeVMId() const
	{
		FNiagaraVMExecutableDataId Id;
		GetParticleUpdateScript()->ComputeVMCompilationId(Id, FGuid(), nullptr);
		return Id;
	}

	/**
	 * The graph part of the VM id comes from the cached compile ids, which are only built when the process can compile shaders. A test
	 * that needs it fails here rather than passing without checking anything.
	 */
	bool RequireGraphCompileIds()
	{
		if (!AllowShaderCompiling())
		{
			AddError(TEXT("The VM compilation id has no graph hash in a process that cannot compile shaders; the graph edit cannot be checked."));
			return false;
		}
		return true;
	}
END_DEFINE_SPEC(FNiagaraCompileIdSpec)

void FNiagaraCompileIdSpec::Define()
{
	BeforeEach([this]()
	{
		// Fixture graph helpers transact; preserve the user buffer and any active transaction.
		TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
		TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
		TestBuffer->Initialize(1024 * 1024);
		TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
		TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
		// Module graph: input map -> map set (one float input with a default value) -> output map.
		ModuleScript.Reset(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient));
		ModuleScript->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptSource* ScriptSource = NewObject<UNiagaraScriptSource>(ModuleScript.Get(), NAME_None, RF_Transient);
		Graph = NewObject<UNiagaraGraph>(ScriptSource, NAME_None, RF_Transient);
		ScriptSource->NodeGraph = Graph;
		ModuleScript->SetSource(ScriptSource, FGuid());
		UNiagaraNodeOutput* OutputNode = FNiagaraStackGraphUtilities::ResetGraphForOutput(*Graph, ENiagaraScriptUsage::Module, FGuid());

		FGraphNodeCreator<UNiagaraNodeParameterMapSet> SetNodeCreator(*Graph);
		SetNode = SetNodeCreator.CreateNode();
		SetNodeCreator.Finalize();
		FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(SetNode, true, FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.TestValue")));

		UEdGraphPin* OutputMapPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*OutputNode);
		UEdGraphPin* InputMapPin = OutputMapPin != nullptr && OutputMapPin->LinkedTo.Num() == 1 ? OutputMapPin->LinkedTo[0] : nullptr;
		if (OutputMapPin != nullptr && InputMapPin != nullptr)
		{
			OutputMapPin->BreakAllPinLinks();
			FNiagaraStackGraphUtilities::GetParameterMapInputPin(*SetNode)->MakeLinkTo(InputMapPin);
			FNiagaraStackGraphUtilities::GetParameterMapOutputPin(*SetNode)->MakeLinkTo(OutputMapPin);
		}

		ValuePin = SetNode->FindPin(FName(TEXT("Module.TestValue")), EGPD_Input);
	});

	AfterEach([this]()
	{
		ValuePin = nullptr;
		SetNode = nullptr;
		Graph = nullptr;
		if (ModuleScript.IsValid())
		{
			ModuleScript->MarkAsGarbage();
		}
		ModuleScript.Reset();
	});

	It(TEXT("SemanticEditChangesCompileHash"), [this]()
	{
		if (SkipWithoutShaderCompiling())
		{
			return;
		}
		if (!TestNotNull(TEXT("The fixture map set node has the float input pin"), ValuePin))
		{
			return;
		}
		TestTrue(TEXT("The fixture map set node is reachable from the module output"), FNiagaraStackGraphUtilities::GetParameterMapOutputPin(*SetNode)->LinkedTo.Num() == 1);

		const FNiagaraCompileHash HashBefore = RebuildAndGetModuleHash();
		TestTrue(TEXT("The module usage has a valid compile hash"), HashBefore.IsValid());

		TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
		GetDefault<UEdGraphSchema_Niagara>()->TrySetDefaultValue(*ValuePin, TEXT("2.5"));
		const FNiagaraCompileHash HashAfter = RebuildAndGetModuleHash();
		TestTrue(TEXT("The module usage still has a valid compile hash after the edit"), HashAfter.IsValid());
		TestNotEqual(TEXT("Changing a pin default value changes the module compile hash (else stale compiled data is reused)"), HashAfter.GetHash(), HashBefore.GetHash());
	});

	It(TEXT("SemanticEditChangesGraphChangeId"), [this]()
	{
		if (!TestNotNull(TEXT("The fixture map set node has the float input pin"), ValuePin))
		{
			return;
		}

		const FGuid ChangeIdBefore = Graph->GetChangeID();
		TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
		GetDefault<UEdGraphSchema_Niagara>()->TrySetDefaultValue(*ValuePin, TEXT("2.5"));
		TestNotEqual(TEXT("Changing a pin default value changes the graph ChangeId that gates compile id rebuilds"), Graph->GetChangeID().ToString(), ChangeIdBefore.ToString());
	});

	It(TEXT("CosmeticEditKeepsCompileHash"), [this]()
	{
		if (SkipWithoutShaderCompiling())
		{
			return;
		}

		const FNiagaraCompileHash HashBefore = RebuildAndGetModuleHash();
		TestTrue(TEXT("The module usage has a valid compile hash"), HashBefore.IsValid());

		SetNode->NodePosX += 320;
		SetNode->NodePosY -= 160;
		SetNode->NodeComment = TEXT("A comment does not change what the script computes");
		SetNode->bCommentBubbleVisible = true;
		// Force the cached ids to be rebuilt, so the hash below is recomputed from the moved and commented node.
		Graph->MarkGraphRequiresSynchronization(TEXT("Test"));

		TestEqual(TEXT("Moving and commenting a node leaves the module compile hash unchanged (else cosmetic edits trigger recompiles)"), RebuildAndGetModuleHash().GetHash(), HashBefore.GetHash());
	});

	It(TEXT("MapPropertyHashIgnoresInsertionOrder"), [this]()
	{
		FNiagaraCompileIdTestMapData Forward;
		Forward.Values.Add(FName(TEXT("Alpha")), 1);
		Forward.Values.Add(FName(TEXT("Beta")), 2);
		Forward.Values.Add(FName(TEXT("Gamma")), 3);

		FNiagaraCompileIdTestMapData Reversed;
		Reversed.Values.Add(FName(TEXT("Gamma")), 3);
		Reversed.Values.Add(FName(TEXT("Beta")), 2);
		Reversed.Values.Add(FName(TEXT("Alpha")), 1);

		FNiagaraCompileIdTestMapData DifferentValue = Forward;
		DifferentValue.Values[FName(TEXT("Beta"))] = 5;

		const FNiagaraCompileHash ForwardHash = HashMapData(Forward);
		TestNotEqual(TEXT("A different map value gives a different hash, so the map contents are hashed at all"), HashMapData(DifferentValue).GetHash(), ForwardHash.GetHash());
		TestEqual(TEXT("The same map contents inserted in a different order give the same hash (else cooks are not deterministic)"), HashMapData(Reversed).GetHash(), ForwardHash.GetHash());
	});
	Describe(TEXT("VMCompilationId"), [this]()
	{
		AfterEach([this]()
		{
			VMEmitter = FVersionedNiagaraEmitter();
			VMSystem.Reset();
		});

		It(TEXT("IsStableWithoutEdits"), [this]()
		{
			TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
			TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->Initialize(1024 * 1024);
			TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
			TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
			if (RequireGraphCompileIds() == false || BuildVMFixture() == false)
			{
				return;
			}
			const FNiagaraVMExecutableDataId First = ComputeVMId();
			TestTrue(TEXT("The VM compilation id has a valid base script compile hash"), First.BaseScriptCompileHash.IsValid());
			TestTrue(TEXT("Computing the VM compilation id twice with no edit gives the same id (else every load recompiles)"), ComputeVMId() == First);
		});

		It(TEXT("EmitterSimulationSettingsChangeIt"), [this]()
		{
			TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
			TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->Initialize(1024 * 1024);
			TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
			TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
			if (RequireGraphCompileIds() == false || BuildVMFixture() == false)
			{
				return;
			}
			FVersionedNiagaraEmitterData* EmitterData = VMEmitter.GetEmitterData();
			const bool bOriginalLocalSpace = EmitterData->bLocalSpace;
			const FNiagaraVMExecutableDataId Before = ComputeVMId();

			EmitterData->bLocalSpace = !bOriginalLocalSpace;
			const FNiagaraVMExecutableDataId LocalSpaceToggled = ComputeVMId();
			TestFalse(TEXT("Toggling emitter local space changes the VM compilation id (else stale world/local space bytecode is reused)"), LocalSpaceToggled == Before);
			EmitterData->bLocalSpace = bOriginalLocalSpace;
			TestTrue(TEXT("Restoring emitter local space restores the VM compilation id"), ComputeVMId() == Before);

			EmitterData->DeterminismMode = ENiagaraDeterminismMode::Disabled;
			const FNiagaraVMExecutableDataId DisabledDeterminism = ComputeVMId();
			EmitterData->DeterminismMode = ENiagaraDeterminismMode::Unique;
			const FNiagaraVMExecutableDataId UniqueDeterminism = ComputeVMId();
			TestFalse(TEXT("Enabling emitter determinism changes the VM compilation id"), UniqueDeterminism == DisabledDeterminism);
			EmitterData->DeterminismMode = ENiagaraDeterminismMode::Fixed;
			TestFalse(TEXT("Switching determinism to Fixed changes the VM compilation id (else bytecode seeded from the emitter name is reused)"), ComputeVMId() == UniqueDeterminism);
		});

		It(TEXT("ModuleAddedToTheStackChangesIt"), [this]()
		{
			TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
			TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->Initialize(1024 * 1024);
			TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
			TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
			if (RequireGraphCompileIds() == false || BuildVMFixture() == false)
			{
				return;
			}
			const FNiagaraVMExecutableDataId Before = ComputeVMId();
			const FNiagaraVariable Target(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.VMCompileIdTestValue"));
			if (!TestNotNull(TEXT("A set-parameters module is added to particle update"), FNiagaraStackGraphUtilities::AddParameterModuleToStack({ Target }, *GetParticleUpdateOutput(), INDEX_NONE, { TEXT("1.0") })))
			{
				return;
			}
			const FNiagaraVMExecutableDataId After = ComputeVMId();
			TestNotEqual(TEXT("Adding a module to particle update changes the VM base script compile hash"), After.BaseScriptCompileHash.ToString(), Before.BaseScriptCompileHash.ToString());
			TestFalse(TEXT("Adding a module to particle update changes the VM compilation id (else the stale bytecode is reused)"), After == Before);
		});

		It(TEXT("CosmeticEditsKeepIt"), [this]()
		{
			TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
			TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->Initialize(1024 * 1024);
			TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
			TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
			if (RequireGraphCompileIds() == false || BuildVMFixture() == false)
			{
				return;
			}
			const FNiagaraVMExecutableDataId Before = ComputeVMId();

			UNiagaraNodeOutput* OutputNode = GetParticleUpdateOutput();
			TArray<FNiagaraStackGraphUtilities::FStackNodeGroup> StackGroups;
			FNiagaraStackGraphUtilities::GetStackNodeGroups(*OutputNode, StackGroups);
			UEdGraphNode* Module = nullptr;
			for (const FNiagaraStackGraphUtilities::FStackNodeGroup& StackGroup : StackGroups)
			{
				if (StackGroup.EndNode != nullptr && StackGroup.EndNode != OutputNode && StackGroup.EndNode->IsA<UNiagaraNodeFunctionCall>())
				{
					Module = StackGroup.EndNode;
					break;
				}
			}
			if (!TestNotNull(TEXT("The new emitter has a module in particle update"), Module))
			{
				return;
			}
			Module->NodePosX += 320;
			Module->NodePosY -= 160;
			Module->NodeComment = TEXT("A comment does not change what the script computes");
			OutputNode->NodePosX += 64;
			Cast<UNiagaraGraph>(OutputNode->GetGraph())->MarkGraphRequiresSynchronization(TEXT("Test"));
			VMEmitter.GetEmitterData()->FixedBounds = FBox(FVector(-10.0), FVector(10.0));

			const FNiagaraVMExecutableDataId After = ComputeVMId();
			TestEqual(TEXT("Moving and commenting nodes keeps the VM base script compile hash"), After.BaseScriptCompileHash.ToString(), Before.BaseScriptCompileHash.ToString());
			TestTrue(TEXT("Moving and commenting nodes and changing the fixed bounds keep the VM compilation id (else cosmetic edits force recompiles)"), After == Before);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
