// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraRendererAssetOperations.h"

#include "Containers/Array.h"
#include "DataHierarchyViewModelBase.h"
#include "EdGraph/EdGraph.h"
#include "NiagaraCommon.h"
#include "NiagaraConstants.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterEditorData.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraStackEditorData.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#define LOCTEXT_NAMESPACE "NiagaraRendererAssetOperations"

namespace UE::Niagara::AssetOperations
{

namespace NiagaraRendererAssetOperationsLocal
{
	static bool IsValidRendererMove(TConstArrayView<UNiagaraRendererProperties*> Renderers, const UNiagaraRendererProperties* Renderer, int32 NewIndex)
	{
		if (Renderer == nullptr)
		{
			return false;
		}
		const int32 CurrentIndex = Renderers.IndexOfByKey(Renderer);
		return CurrentIndex != INDEX_NONE && CurrentIndex != NewIndex && Renderers.IsValidIndex(NewIndex);
	}

	static bool IsAddableRendererClass(const FNiagaraEmitterHandle& EmitterHandle, const UClass* RendererClass)
	{
		return RendererClass != nullptr && IsRendererClassSupported(EmitterHandle, RendererClass) && GetDefault<UNiagaraEditorSettings>()->IsVisibleClass(RendererClass);
	}

	static const FNiagaraRendererCreationInfo* FindAddableCreationInfo(const FNiagaraEmitterHandle& EmitterHandle, const UClass* RendererClass)
	{
		if (!IsAddableRendererClass(EmitterHandle, RendererClass))
		{
			return nullptr;
		}
		const FTopLevelAssetPath ClassPath = RendererClass->GetClassPathName();
		return FNiagaraEditorModule::Get().GetRendererCreationInfos().FindByPredicate([&ClassPath](const FNiagaraRendererCreationInfo& CreationInfo) { return CreationInfo.RendererClassPath == ClassPath && CreationInfo.RendererFactory.IsBound(); });
	}

	/** The stack shows a renderer's custom display name from the editor data of the handle's standard emitter, including for stateless handles. */
	static UNiagaraEmitterEditorData* FindStackEditorDataOwner(const FNiagaraEmitterHandle& EmitterHandle)
	{
		const FVersionedNiagaraEmitter Instance = EmitterHandle.GetInstance();
		const FVersionedNiagaraEmitterData* EmitterData = Instance.Emitter != nullptr ? Instance.GetEmitterData() : nullptr;
		return EmitterData != nullptr ? Cast<UNiagaraEmitterEditorData>(EmitterData->GetEditorData()) : nullptr;
	}

	/** Renderer rows and their property rows in the summary view carry the renderer's merge id. */
	static void RemoveRendererSummaryEntries(UHierarchyElement& Element, const FGuid& RendererMergeId)
	{
		const TFunction<bool(const TObjectPtr<UHierarchyElement>&)> IsRendererEntry = [&RendererMergeId](const TObjectPtr<UHierarchyElement>& Child) { return Child != nullptr && Child->GetPersistentIdentity().Guids.Contains(RendererMergeId); };
		if (Element.GetChildren().ContainsByPredicate(IsRendererEntry))
		{
			Element.Modify();
			Element.GetChildrenMutable().RemoveAll(IsRendererEntry);
		}
		for (const TObjectPtr<UHierarchyElement>& Child : Element.GetChildren())
		{
			if (Child != nullptr)
			{
				RemoveRendererSummaryEntries(*Child, RendererMergeId);
			}
		}
	}
}

TConstArrayView<UNiagaraRendererProperties*> GetRenderers(const FNiagaraEmitterHandle& EmitterHandle)
{
	if (EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		const UNiagaraStatelessEmitter* Emitter = EmitterHandle.GetStatelessEmitter();
		return Emitter != nullptr ? TConstArrayView<UNiagaraRendererProperties*>(Emitter->GetRenderers()) : TConstArrayView<UNiagaraRendererProperties*>();
	}

	const FVersionedNiagaraEmitterData* EmitterData = EmitterHandle.GetEmitterData();
	return EmitterData != nullptr ? TConstArrayView<UNiagaraRendererProperties*>(EmitterData->GetRenderers()) : TConstArrayView<UNiagaraRendererProperties*>();
}

bool IsRendererClassSupported(const FNiagaraEmitterHandle& EmitterHandle, const UClass* RendererClass)
{
	static const FName NAME_SupportsStateless(TEXT("SupportsStateless"));
	if (RendererClass == nullptr || !RendererClass->IsChildOf(UNiagaraRendererProperties::StaticClass()) || RendererClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return false;
	}
	return EmitterHandle.GetEmitterMode() != ENiagaraEmitterMode::Stateless || RendererClass->HasMetaData(NAME_SupportsStateless);
}

TArray<UClass*> GetAddableRendererClasses(const FNiagaraEmitterHandle& EmitterHandle)
{
	TArray<UClass*> RendererClasses;
	for (const FNiagaraRendererCreationInfo& CreationInfo : FNiagaraEditorModule::Get().GetRendererCreationInfos())
	{
		UClass* RendererClass = FSoftClassPath(CreationInfo.RendererClassPath.ToString()).ResolveClass();
		if (NiagaraRendererAssetOperationsLocal::FindAddableCreationInfo(EmitterHandle, RendererClass) != nullptr)
		{
			RendererClasses.AddUnique(RendererClass);
		}
	}
	return RendererClasses;
}

UNiagaraRendererProperties* AddRenderer(const FNiagaraEmitterHandle& EmitterHandle, TSubclassOf<UNiagaraRendererProperties> RendererClass, int32 Index, bool bShouldTransact, TArray<FNiagaraVariable>* OutAddedAttributes)
{
	const FNiagaraRendererCreationInfo* CreationInfo = NiagaraRendererAssetOperationsLocal::FindAddableCreationInfo(EmitterHandle, RendererClass.Get());
	return CreationInfo != nullptr ? AddRenderer(EmitterHandle, *CreationInfo, Index, bShouldTransact, OutAddedAttributes) : nullptr;
}

UNiagaraRendererProperties* AddRenderer(const FNiagaraEmitterHandle& EmitterHandle, const FNiagaraRendererCreationInfo& CreationInfo, int32 Index, bool bShouldTransact, TArray<FNiagaraVariable>* OutAddedAttributes)
{
	const bool bStateless = EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless;
	const FVersionedNiagaraEmitter Instance = bStateless ? FVersionedNiagaraEmitter() : EmitterHandle.GetInstance();
	FVersionedNiagaraEmitterData* EmitterData = bStateless ? nullptr : EmitterHandle.GetEmitterData();
	UObject* Owner = bStateless ? static_cast<UObject*>(EmitterHandle.GetStatelessEmitter()) : Instance.Emitter.Get();
	UClass* RendererClass = FSoftClassPath(CreationInfo.RendererClassPath.ToString()).ResolveClass();
	const int32 NumRenderers = GetRenderers(EmitterHandle).Num();
	if (Owner == nullptr || (!bStateless && EmitterData == nullptr) || !NiagaraRendererAssetOperationsLocal::IsAddableRendererClass(EmitterHandle, RendererClass) || !CreationInfo.RendererFactory.IsBound() || (Index != INDEX_NONE && (Index < 0 || Index > NumRenderers)))
	{
		return nullptr;
	}

	const FScopedTransaction Transaction(FNiagaraEditorUtilities::MakeEmitterObjectTransactionText(LOCTEXT("AddNewRenderer", "Add new renderer"), Owner, RendererClass->GetDisplayNameText()), bShouldTransact);
	UNiagaraRendererProperties* Renderer = CreationInfo.RendererFactory.Execute(Owner);
	if (!ensureMsgf(Renderer != nullptr && Renderer->IsA(RendererClass), TEXT("The renderer factory for %s did not create one."), *RendererClass->GetName()))
	{
		return nullptr;
	}

	if (bStateless)
	{
		EmitterHandle.GetStatelessEmitter()->AddRenderer(Renderer, FGuid());
	}
	else
	{
		Instance.Emitter->AddRenderer(Renderer, Instance.Version);
	}
	if (Index != INDEX_NONE && Index != NumRenderers)
	{
		MoveRenderer(EmitterHandle, Renderer, Index, false);
	}

	if (!bStateless)
	{
		for (const FNiagaraVariable& Attribute : GetMissingRendererAttributes(*Renderer, *EmitterData))
		{
			if (AddMissingRendererAttribute(*EmitterData, Attribute, false) && OutAddedAttributes != nullptr)
			{
				OutAddedAttributes->Add(Attribute);
			}
		}
		FNiagaraSystemUpdateContext SystemUpdate(Instance, true);
	}
	return Renderer;
}

bool CanRemoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer)
{
	return Renderer != nullptr && GetRenderers(EmitterHandle).Contains(Renderer);
}

bool RemoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, UNiagaraRendererProperties* Renderer, bool bShouldTransact)
{
	if (!CanRemoveRenderer(EmitterHandle, Renderer))
	{
		return false;
	}

	const FScopedTransaction Transaction(FNiagaraEditorUtilities::MakeEmitterObjectTransactionText(LOCTEXT("DeleteRenderer", "Delete renderer"), Renderer, FText()), bShouldTransact);
	if (UNiagaraEmitterEditorData* EditorData = NiagaraRendererAssetOperationsLocal::FindStackEditorDataOwner(EmitterHandle))
	{
		UNiagaraStackEditorData& StackEditorData = EditorData->GetStackEditorData();
		StackEditorData.Modify();
		StackEditorData.SetStackEntryDisplayName(FNiagaraStackGraphUtilities::StackKeys::GenerateStackRendererEditorDataKey(*Renderer), FText());
		// An open summary view would prune these after the transaction closes, so undo could not restore them.
		if (UHierarchyRoot* SummaryRoot = EditorData->GetSummaryRoot())
		{
			NiagaraRendererAssetOperationsLocal::RemoveRendererSummaryEntries(*SummaryRoot, Renderer->GetMergeId());
		}
	}

	// Recording the renderer gives undo and redo its PostEditUndo, which reinitializes running instances even with no editor open.
	Renderer->Modify();
	if (EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		EmitterHandle.GetStatelessEmitter()->RemoveRenderer(Renderer, FGuid());
	}
	else
	{
		const FVersionedNiagaraEmitter Instance = EmitterHandle.GetInstance();
		Instance.Emitter->RemoveRenderer(Renderer, Instance.Version);
	}
	return true;
}

TArray<FNiagaraVariable> GetMissingRendererAttributes(UNiagaraRendererProperties& Renderer, const FVersionedNiagaraEmitterData& EmitterData)
{
	TArray<FNiagaraVariable> MissingAttributes;
	const UNiagaraScript* Script = EmitterData.SpawnScriptProps.Script;
	if (Script == nullptr || !Script->IsReadyToRun(ENiagaraSimTarget::CPUSim))
	{
		return MissingAttributes;
	}

	for (const FNiagaraVariable& RequiredAttribute : Renderer.GetRequiredAttributes())
	{
		// The compiled attribute list is not namespaced.
		FString AttributeName = RequiredAttribute.GetName().ToString();
		AttributeName.RemoveFromStart(TEXT("Particles."));
		const FName UnqualifiedName(*AttributeName);
		if (!Script->GetVMExecutableData().Attributes.ContainsByPredicate([&UnqualifiedName](const FNiagaraVariable& Attribute) { return Attribute.GetName() == UnqualifiedName; }))
		{
			MissingAttributes.Add(RequiredAttribute);
		}
	}
	return MissingAttributes;
}

bool AddMissingRendererAttribute(const FVersionedNiagaraEmitterData& EmitterData, const FNiagaraVariable& Attribute, bool bShouldTransact)
{
	const UNiagaraScript* Script = EmitterData.SpawnScriptProps.Script;
	const UNiagaraScriptSource* Source = Script != nullptr ? Cast<UNiagaraScriptSource>(Script->GetLatestSource()) : nullptr;
	UNiagaraGraph* Graph = Source != nullptr ? Source->NodeGraph.Get() : nullptr;
	UNiagaraNodeOutput* OutputNode = Graph != nullptr ? Graph->FindOutputNode(ENiagaraScriptUsage::ParticleSpawnScript) : nullptr;
	if (OutputNode == nullptr)
	{
		return false;
	}

	TArray<FNiagaraStackGraphUtilities::FStackNodeGroup> StackNodeGroups;
	FNiagaraStackGraphUtilities::GetStackNodeGroups(*OutputNode, StackNodeGroups);
	if (StackNodeGroups.Num() < 2)
	{
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("FixRendererError", "Fixing rendering module error: Add Attribute"), bShouldTransact);
	Graph->Modify();

	FGraphNodeCreator<UNiagaraNodeAssignment> NodeBuilder(*Graph);
	UNiagaraNodeAssignment* NewAssignmentNode = NodeBuilder.CreateNode();
	const FString DefaultValue = FNiagaraConstants::GetAttributeDefaultValue(Attribute);
	NewAssignmentNode->AddAssignmentTarget(Attribute, &DefaultValue);
	NodeBuilder.Finalize();

	FNiagaraStackGraphUtilities::FStackNodeGroup AssignmentGroup;
	AssignmentGroup.StartNodes.Add(NewAssignmentNode);
	AssignmentGroup.EndNode = NewAssignmentNode;
	FNiagaraStackGraphUtilities::FStackNodeGroup& OutputGroup = StackNodeGroups[StackNodeGroups.Num() - 1];
	FNiagaraStackGraphUtilities::FStackNodeGroup& OutputGroupPrevious = StackNodeGroups[StackNodeGroups.Num() - 2];
	FNiagaraStackGraphUtilities::ConnectStackNodeGroup(AssignmentGroup, OutputGroupPrevious, OutputGroup);
	FNiagaraStackGraphUtilities::RelayoutGraph(*Graph);
	return true;
}

bool HasBaseRenderer(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer)
{
	if (EmitterHandle.GetEmitterMode() != ENiagaraEmitterMode::Standard)
	{
		return false;
	}

	const FVersionedNiagaraEmitter Emitter = EmitterHandle.GetInstance();
	const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	if (EmitterData == nullptr || Renderer == nullptr || !EmitterData->GetRenderers().Contains(Renderer))
	{
		return false;
	}

	const FVersionedNiagaraEmitter Parent = EmitterData->GetParent();
	return Parent.GetEmitterData() != nullptr && FNiagaraScriptMergeManager::Get()->HasBaseRenderer(Parent, Renderer->GetMergeId());
}

bool CanResetRendererToBase(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer)
{
	if (!HasBaseRenderer(EmitterHandle, Renderer))
	{
		return false;
	}
	const FVersionedNiagaraEmitter Instance = EmitterHandle.GetInstance();
	return FNiagaraScriptMergeManager::Get()->IsRendererDifferentFromBase(Instance, Instance.GetEmitterData()->GetParent(), Renderer->GetMergeId());
}

UNiagaraRendererProperties* ResetRendererToBase(const FNiagaraEmitterHandle& EmitterHandle, UNiagaraRendererProperties* Renderer, bool bShouldTransact)
{
	if (!CanResetRendererToBase(EmitterHandle, Renderer))
	{
		return nullptr;
	}

	const FVersionedNiagaraEmitter Instance = EmitterHandle.GetInstance();
	const FVersionedNiagaraEmitterData* EmitterData = Instance.GetEmitterData();
	const FGuid MergeId = Renderer->GetMergeId();
	const int32 Index = EmitterData->GetRenderers().IndexOfByKey(Renderer);
	const FScopedTransaction Transaction(FNiagaraEditorUtilities::MakeEmitterObjectTransactionText(LOCTEXT("ResetRendererToBase", "Reset renderer to base"), Renderer, FText()), bShouldTransact);
	// Recording the renderer gives undo and redo its PostEditUndo, which reinitializes running instances even with no editor open.
	Renderer->Modify();
	FNiagaraScriptMergeManager::Get()->ResetRendererToBase(Instance, EmitterData->GetParent(), MergeId);

	UNiagaraRendererProperties* const* FoundReplacement = EmitterData->GetRenderers().FindByPredicate([&MergeId](const UNiagaraRendererProperties* Candidate) { return Candidate->GetMergeId() == MergeId; });
	UNiagaraRendererProperties* Replacement = FoundReplacement != nullptr ? *FoundReplacement : nullptr;
	if (!ensureMsgf(Replacement != nullptr && Replacement != Renderer, TEXT("Resetting renderer %s to its parent's did not replace it."), *Renderer->GetName()))
	{
		return nullptr;
	}
	// The merge appends the replacement.
	MoveRenderer(EmitterHandle, Replacement, Index, false);

	// The stack keys the renderer's rows, property rows and summary rows by object name, so the replacement takes the original's.
	const FString OriginalName = Renderer->GetName();
	Replacement->SetFlags(RF_Transactional);
	Renderer->Rename(*MakeUniqueObjectName(Renderer->GetOuter(), Renderer->GetClass()).ToString(), nullptr, REN_DontCreateRedirectors);
	Replacement->Rename(*OriginalName, nullptr, REN_DontCreateRedirectors);
	return Replacement;
}

bool CanMoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer, int32 NewIndex)
{
	if (EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		UNiagaraStatelessEmitter* Emitter = EmitterHandle.GetStatelessEmitter();
		return Emitter != nullptr && NiagaraRendererAssetOperationsLocal::IsValidRendererMove(Emitter->GetRenderers(), Renderer, NewIndex);
	}

	const FVersionedNiagaraEmitter Emitter = EmitterHandle.GetInstance();
	const FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	return EmitterData != nullptr && NiagaraRendererAssetOperationsLocal::IsValidRendererMove(EmitterData->GetRenderers(), Renderer, NewIndex);
}

bool MoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bShouldTransact)
{
	if (EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
	{
		UNiagaraStatelessEmitter* Emitter = EmitterHandle.GetStatelessEmitter();
		if (!CanMoveRenderer(EmitterHandle, Renderer, NewIndex))
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("MoveRenderer", "Move renderer"), bShouldTransact);
		Renderer->Modify();
		Emitter->MoveRenderer(Renderer, NewIndex, FGuid());
		return true;
	}

	const FVersionedNiagaraEmitter Emitter = EmitterHandle.GetInstance();
	if (!CanMoveRenderer(EmitterHandle, Renderer, NewIndex))
	{
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveRenderer", "Move renderer"), bShouldTransact);
	Renderer->Modify();
	Emitter.Emitter->MoveRenderer(Renderer, NewIndex, Emitter.Version);
	return true;
}

}

#undef LOCTEXT_NAMESPACE
