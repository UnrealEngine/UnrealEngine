// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
#include "Misc/Guid.h"
#include "NiagaraDeterministicIds.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraGraph.h"
#include "NiagaraNode.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraEmitterMergeOnLoadIdsTest, "System.Plugins.Niagara.DeterministicIds.EmitterMergeOnLoadIdsAreStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraEmitterMergeOnLoadIdsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEmitterMergeIdTest_%s"), *FGuid::NewGuid().ToString()));

	// Builds a child of a versioned parent emitter with a module the parent lacks, merges it from the parent as a load does, and
	// returns the ids of the merged child and its graph. Every merge re-adds the child's own module to a new copy of the parent.
	auto MergeChildDuringLoad = [this, Package]()
	{
		TArray<FGuid> Ids;
		FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);

		UNiagaraEmitter* Parent = NewObject<UNiagaraEmitter>(Package, FName("Parent"), RF_Transactional);
		UNiagaraEmitterFactoryNew::InitializeEmitter(Parent, false);
		Parent->EnableVersioning();
		UNiagaraEmitter* Child = UNiagaraEmitter::CreateWithParentAndOwner(FVersionedNiagaraEmitter(Parent, Parent->GetExposedVersion().VersionGuid), Package, FName("Child"), RF_Transactional);

		FVersionedNiagaraEmitterData* ChildData = Child != nullptr ? Child->GetLatestEmitterData() : nullptr;
		UNiagaraNodeOutput* OutputNode = ChildData != nullptr && ChildData->UpdateScriptProps.Script != nullptr ? FNiagaraEditorUtilities::GetScriptOutputNode(*ChildData->UpdateScriptProps.Script) : nullptr;
		TestNotNull(TEXT("The child emitter has a particle update output node"), OutputNode);
		if (Child != nullptr && OutputNode != nullptr)
		{
			const TArray<FNiagaraVariable> Variables = { FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.MergeIdTest")) };
			FNiagaraStackGraphUtilities::AddParameterModuleToStack(Variables, *OutputNode, INDEX_NONE, { TEXT("1.0") });
			Child->MergeChangesFromParent();

			ChildData = Child->GetLatestEmitterData();
			Ids.Add(Child->GetChangeId());
			Ids.Add(ChildData->Version.VersionGuid);
			if (const UNiagaraEmitter* ParentAtLastMerge = ChildData->VersionedParentAtLastMerge.Emitter)
			{
				Ids.Add(ParentAtLastMerge->GetChangeId());
				Ids.Add(ParentAtLastMerge->GetLatestEmitterData()->Version.VersionGuid);
			}

			const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(ChildData->GraphSource);
			const UNiagaraGraph* Graph = nullptr;
			if (Source != nullptr)
			{
				Graph = Source->NodeGraph;
			}
			TestNotNull(TEXT("The merged child has a graph"), Graph);
			if (Graph != nullptr)
			{
				for (const UEdGraphNode* Node : Graph->Nodes)
				{
					Ids.Add(Node->NodeGuid);
					if (const UNiagaraNode* NiagaraNode = Cast<UNiagaraNode>(Node))
					{
						Ids.Add(NiagaraNode->GetChangeId());
					}
					for (const UEdGraphPin* Pin : Node->Pins)
					{
						Ids.Add(Pin->PinId);
						Ids.Add(Pin->PersistentGuid);
					}
				}
			}
		}

		for (UNiagaraEmitter* Emitter : { Child, Parent })
		{
			if (Emitter != nullptr)
			{
				Emitter->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
				Emitter->MarkAsGarbage();
			}
		}
		return Ids;
	};

	// The first merge leaves its copy in the transient package, which moves the name counter the second merge's copy would use.
	const TArray<FGuid> FirstIds = MergeChildDuringLoad();
	const TArray<FGuid> SecondIds = MergeChildDuringLoad();
	TestTrue(TEXT("The merged graph has nodes"), FirstIds.Num() > 0);
	if (TestEqual(TEXT("Both merges give the merged graph the same number of ids"), SecondIds.Num(), FirstIds.Num()))
	{
		int32 NumDifferentIds = 0;
		for (int32 Index = 0; Index < FirstIds.Num(); ++Index)
		{
			NumDifferentIds += FirstIds[Index] != SecondIds[Index] ? 1 : 0;
		}
		TestEqual(TEXT("Merging the same saved emitters again gives the merged graph the same ids (number that differ)"), NumDifferentIds, 0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
