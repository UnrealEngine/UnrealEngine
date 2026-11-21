// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "NiagaraGraph.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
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

	/** RebuildCachedCompileIds does nothing without shader compiling (for example under -nullrhi), so nothing can be checked. */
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
}

#endif // WITH_DEV_AUTOMATION_TESTS
