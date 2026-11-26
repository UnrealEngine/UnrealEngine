// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraScratchPadAssetOperations.h"

#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#define LOCTEXT_NAMESPACE "NiagaraScratchPadAssetOperations"

namespace UE::Niagara::AssetOperations
{

namespace ScratchPadPrivate
{
	/** A scratch pad Owner no longer lists, which stays in Owner for undo. */
	UNiagaraScript* FindRemovedScratchPad(const UObject& Owner, const TArray<TObjectPtr<UNiagaraScript>>& Scripts, FName Name)
	{
		UNiagaraScript* Existing = Cast<UNiagaraScript>(StaticFindObjectFast(UNiagaraScript::StaticClass(), const_cast<UObject*>(&Owner), Name));
		const bool bIsScratchPadUsage = Existing != nullptr && (Existing->GetUsage() == ENiagaraScriptUsage::Module || Existing->GetUsage() == ENiagaraScriptUsage::Function || Existing->GetUsage() == ENiagaraScriptUsage::DynamicInput);
		return bIsScratchPadUsage && !Scripts.Contains(Existing) ? Existing : nullptr;
	}

	/** The stack input override pin a dynamic input call supplies, null for a call that supplies none. */
	UEdGraphPin* FindDynamicInputOverridePin(const UNiagaraNodeFunctionCall& Caller)
	{
		for (const UEdGraphPin* Pin : Caller.Pins)
		{
			if (Pin->Direction != EGPD_Output)
			{
				continue;
			}
			for (UEdGraphPin* Linked : Pin->LinkedTo)
			{
				if (Linked != nullptr && Cast<UNiagaraNodeParameterMapSet>(Linked->GetOwningNode()) != nullptr)
				{
					return Linked;
				}
			}
		}
		return nullptr;
	}
}

FOnScratchPadListChanged& OnScratchPadListChanged()
{
	static FOnScratchPadListChanged Delegate;
	return Delegate;
}

FOnScratchPadChanged& OnScratchPadChanged()
{
	static FOnScratchPadChanged Delegate;
	return Delegate;
}

bool CanNameScratchPad(const UObject& Owner, const TArray<TObjectPtr<UNiagaraScript>>& Scripts, FName Name, FText& OutReason)
{
	UObject* Existing = StaticFindObjectFast(UObject::StaticClass(), const_cast<UObject*>(&Owner), Name);
	if (Existing == nullptr || ScratchPadPrivate::FindRemovedScratchPad(Owner, Scripts, Name) != nullptr)
	{
		return true;
	}
	UNiagaraScript* ExistingScript = Cast<UNiagaraScript>(Existing);
	OutReason = ExistingScript != nullptr && Scripts.Contains(ExistingScript)
		? FText::Format(LOCTEXT("ScratchPadNameTaken", "'{0}' already has a scratch pad named '{1}'."), FText::FromString(Owner.GetPathName()), FText::FromName(Name))
		: FText::Format(LOCTEXT("ScratchPadNameInUse", "'{0}' is the name of '{1}'s {2}; choose another."), FText::FromName(Name), FText::FromString(Owner.GetName()), FText::FromString(Existing->GetClass()->GetName()));
	return false;
}

UNiagaraScript* AddScratchPad(UObject& Owner, TArray<TObjectPtr<UNiagaraScript>>& Scripts, const UNiagaraScript& Source, FName Name, bool bMakeUnique, bool bShouldTransact)
{
	FText Reason;
	const bool bCanName = CanNameScratchPad(Owner, Scripts, Name, Reason);
	if (!bCanName && !bMakeUnique)
	{
		return nullptr;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddScratchPad", "Add scratch pad script"), bShouldTransact);
	// Without it, undoing the add would leave the script listed in its outer.
	Owner.SetFlags(RF_Transactional);
	Owner.Modify();
	if (UNiagaraScript* Removed = ScratchPadPrivate::FindRemovedScratchPad(Owner, Scripts, Name))
	{
		Removed->SetFlags(RF_Transactional);
		Removed->Rename(*MakeUniqueObjectName(&Owner, UNiagaraScript::StaticClass(), Name).ToString(), nullptr, REN_DontCreateRedirectors);
	}
	const FName CopyName = bCanName ? Name : MakeUniqueObjectName(&Owner, UNiagaraScript::StaticClass(), Name);
	UNiagaraScript* Copy = DuplicateObject<UNiagaraScript>(&Source, &Owner, CopyName);
	Copy->ClearFlags(RF_Standalone | RF_Public | RF_Transient);
	Scripts.Add(Copy);
	return Copy;
}

void RemoveScratchPad(UObject& Owner, TArray<TObjectPtr<UNiagaraScript>>& Scripts, UNiagaraScript& Script, bool bShouldTransact)
{
	const FScopedTransaction Transaction(LOCTEXT("RemoveScratchPad", "Delete scratch pad script"), bShouldTransact);
	TArray<UNiagaraNodeFunctionCall*> Callers;
	FNiagaraEditorUtilities::GetReferencingFunctionCallNodes(&Script, Callers);
	for (UNiagaraNodeFunctionCall* Caller : Callers)
	{
		Caller->Modify();
		Caller->FunctionScript = nullptr;
	}
	Owner.Modify();
	Scripts.Remove(&Script);
}

void RemoveScratchPadAndCallers(UNiagaraSystem& System, UObject& Owner, TArray<TObjectPtr<UNiagaraScript>>& Scripts, UNiagaraScript& Script, bool bShouldTransact)
{
	const FScopedTransaction Transaction(LOCTEXT("RemoveScratchPadAndCallers", "Delete scratch pad script"), bShouldTransact);
	TArray<UNiagaraNodeFunctionCall*> Callers;
	FNiagaraEditorUtilities::GetReferencingFunctionCallNodes(&Script, Callers);
	for (UNiagaraNodeFunctionCall* Caller : Callers)
	{
		// A call nested in a dynamic input removed earlier in the loop has already left its graph.
		UEdGraph* Graph = Caller->GetGraph();
		FGuid EmitterHandleId;
		if (Graph == nullptr || !Graph->Nodes.Contains(Caller) || !FindStackEmitterHandleId(System, *Caller, EmitterHandleId))
		{
			continue;
		}
		if (Script.GetUsage() == ENiagaraScriptUsage::Module)
		{
			RemoveModule(System, EmitterHandleId, *Caller, false);
		}
		else if (UEdGraphPin* OverridePin = ScratchPadPrivate::FindDynamicInputOverridePin(*Caller))
		{
			UEdGraphNode* OverrideNode = OverridePin->GetOwningNode();
			FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*OverridePin);
			OverrideNode->Modify();
			OverrideNode->RemovePin(OverridePin);
			CastChecked<UNiagaraGraph>(Graph)->NotifyGraphNeedsRecompile();
			FNiagaraStackGraphUtilities::RelayoutGraph(*Graph);
		}
	}
	RemoveScratchPad(Owner, Scripts, Script, false);
	System.RequestCompile(false);
	OnScratchPadListChanged().Broadcast(Owner);
}

void RefreshScriptCallers(UNiagaraScript& Script, const TCHAR* Reason, bool bShouldTransact)
{
	const FScopedTransaction Transaction(LOCTEXT("RefreshScriptCallers", "Refresh modules calling a script"), bShouldTransact);
	TArray<UNiagaraNodeFunctionCall*> Callers;
	FNiagaraEditorUtilities::GetReferencingFunctionCallNodes(&Script, Callers);
	for (UNiagaraNodeFunctionCall* Caller : Callers)
	{
		// Recorded before the pins change, so undo restores the pins along with the script.
		Caller->Modify();
		Caller->RefreshFromExternalChanges();
		Caller->MarkNodeRequiresSynchronization(Reason, true);
	}
}

}

#undef LOCTEXT_NAMESPACE
