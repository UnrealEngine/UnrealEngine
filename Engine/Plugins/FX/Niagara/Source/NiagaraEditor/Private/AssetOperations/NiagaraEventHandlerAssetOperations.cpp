// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraEventHandlerAssetOperations.h"

#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNode.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#define LOCTEXT_NAMESPACE "NiagaraEventHandlerAssetOperations"

namespace UE::Niagara::AssetOperations
{
namespace Private
{

	FNiagaraEventScriptProperties* FindEventHandler(const UNiagaraScript& Script)
	{
		if (Script.GetUsage() != ENiagaraScriptUsage::ParticleEventScript)
		{
			return nullptr;
		}

		FVersionedNiagaraEmitterData* EmitterData = Script.GetOuterEmitter().GetEmitterData();
		return EmitterData ? EmitterData->EventHandlerScriptProps.FindByPredicate([&Script](const FNiagaraEventScriptProperties& Handler)
		{
			return Handler.Script == &Script;
		}) : nullptr;
	}

	const FNiagaraEventScriptProperties* FindBaseEventHandler(const UNiagaraScript& Script)
	{
		const FVersionedNiagaraEmitterData* EmitterData = Script.GetOuterEmitter().GetEmitterData();
		const FVersionedNiagaraEmitterData* BaseData = EmitterData ? EmitterData->GetParent().GetEmitterData() : nullptr;
		return BaseData ? BaseData->GetEventHandlers().FindByPredicate([&Script](const FNiagaraEventScriptProperties& Handler)
		{
			return Handler.Script != nullptr && Handler.Script->GetUsageId() == Script.GetUsageId();
		}) : nullptr;
	}

	bool IsActiveEmitter(const FVersionedNiagaraEmitter& Emitter)
	{
		const UNiagaraSystem* System = Emitter.Emitter ? Emitter.Emitter->GetTypedOuter<UNiagaraSystem>() : nullptr;
		if (System == nullptr)
		{
			return true;
		}

		const FNiagaraEmitterHandle* Handle = System->GetEmitterHandles().FindByPredicate([&Emitter](const FNiagaraEmitterHandle& Candidate)
		{
			return Candidate.GetInstance().Emitter == Emitter.Emitter;
		});
		return Handle != nullptr && Handle->GetEmitterMode() == ENiagaraEmitterMode::Standard && Handle->GetEmitterData() == Emitter.GetEmitterData();
	}

	bool HasValidExecutionMode(const FNiagaraEventScriptProperties& Properties)
	{
		return Properties.ExecutionMode == EScriptExecutionMode::EveryParticle || Properties.ExecutionMode == EScriptExecutionMode::SpawnedParticles || Properties.ExecutionMode == EScriptExecutionMode::SingleParticle;
	}

	bool AreSettingsEqual(const FNiagaraEventScriptProperties& Left, const FNiagaraEventScriptProperties& Right)
	{
		for (TFieldIterator<FProperty> Property(FNiagaraEventScriptProperties::StaticStruct(), EFieldIteratorFlags::ExcludeSuper); Property; ++Property)
		{
			if (!Property->Identical_InContainer(&Left, &Right))
			{
				return false;
			}
		}

		return true;
	}

	void CopySettings(FNiagaraEventScriptProperties& Destination, const FNiagaraEventScriptProperties& Source)
	{
		// Base members belong to the script and compiled data, not to handler configuration.
		for (TFieldIterator<FProperty> Property(FNiagaraEventScriptProperties::StaticStruct(), EFieldIteratorFlags::ExcludeSuper); Property; ++Property)
		{
			Property->CopyCompleteValue_InContainer(&Destination, &Source);
		}
	}

}

FOnEventHandlerListChanged& OnEventHandlerListChanged()
{
	static FOnEventHandlerListChanged Delegate;
	return Delegate;
}

UNiagaraScript* AddEventHandler(const FVersionedNiagaraEmitter& Emitter, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact)
{
	FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	if (Emitter.Emitter == nullptr || Source == nullptr || Source->NodeGraph == nullptr || !Private::IsActiveEmitter(Emitter) || !Private::HasValidExecutionMode(Properties))
	{
		return nullptr;
	}

	if (const UNiagaraSystem* System = Emitter.Emitter->GetTypedOuter<UNiagaraSystem>())
	{
		FNiagaraEditorUtilities::KillSystemInstances(*System);
	}

	const FScopedTransaction Transaction(LOCTEXT("AddNewEventHandlerTransaction", "Add new event handler"), bShouldTransact);
	FNiagaraEventScriptProperties Handler;
	Private::CopySettings(Handler, Properties);
	Handler.Script = NewObject<UNiagaraScript>(Emitter.Emitter, MakeUniqueObjectName(Emitter.Emitter, UNiagaraScript::StaticClass(), "EventScript"), RF_Transactional);
	Handler.Script->SetUsage(ENiagaraScriptUsage::ParticleEventScript);
	Handler.Script->SetUsageId(FGuid::NewGuid());
	Handler.Script->SetLatestSource(Source);
	Emitter.Emitter->Modify();
	Emitter.Emitter->AddEventHandler(Handler, Emitter.Version);
	FNiagaraStackGraphUtilities::ResetGraphForOutput(*Source->NodeGraph, ENiagaraScriptUsage::ParticleEventScript, Handler.Script->GetUsageId());
	if (Handler.SourceEmitterID.IsValid())
	{
		UNiagaraSystem::RecomputeExecutionOrderForEmitter(Emitter);
	}

	UNiagaraSystem::RequestCompileForEmitter(Emitter);
	OnEventHandlerListChanged().Broadcast(Emitter);
	return Handler.Script;
}

bool RemoveEventHandler(UNiagaraScript& Script, bool bShouldTransact)
{
	const TConstStructView<FNiagaraEventScriptProperties> Handler = GetEventHandlerProperties(Script);
	const FVersionedNiagaraEmitter Emitter = Script.GetOuterEmitter();
	FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	if (!Handler.IsValid() || Source == nullptr || Source->NodeGraph == nullptr || IsEventHandlerInherited(Script))
	{
		return false;
	}

	FNiagaraSystemUpdateContext UpdateContext;
	UpdateContext.SetDestroyOnAdd(true);
	UpdateContext.Add(Emitter, true);
	const FText DisplayName = FText::Format(LOCTEXT("FormatEventScriptDisplayName", "Event Handler - Source: {0}"), FText::FromName(Handler->SourceEventName));
	const bool bHasSourceEmitter = Handler->SourceEmitterID.IsValid();
	const FScopedTransaction Transaction(FText::Format(LOCTEXT("DeleteEventHandler", "Deleted {0}"), DisplayName), bShouldTransact);
	Emitter.Emitter->Modify();
	Source->NodeGraph->Modify();
	TArray<UNiagaraNode*> Nodes;
	Source->NodeGraph->BuildTraversal(Nodes, ENiagaraScriptUsage::ParticleEventScript, Script.GetUsageId());
	for (UNiagaraNode* Node : Nodes)
	{
		Node->Modify();
	}

	Emitter.Emitter->RemoveEventHandlerByUsageId(Script.GetUsageId(), Emitter.Version);
	for (UNiagaraNode* Node : Nodes)
	{
		Node->DestroyNode();
	}

	if (bHasSourceEmitter)
	{
		UNiagaraSystem::RecomputeExecutionOrderForEmitter(Emitter);
	}

	UNiagaraSystem::RequestCompileForEmitter(Emitter);
	OnEventHandlerListChanged().Broadcast(Emitter);
	return true;
}

TConstStructView<FNiagaraEventScriptProperties> GetEventHandlerProperties(const UNiagaraScript& Script)
{
	const FNiagaraEventScriptProperties* Handler = Private::FindEventHandler(Script);
	return Handler ? TConstStructView<FNiagaraEventScriptProperties>(*Handler) : TConstStructView<FNiagaraEventScriptProperties>();
}

bool SetEventHandlerProperties(UNiagaraScript& Script, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact)
{
	FNiagaraEventScriptProperties* Handler = Private::FindEventHandler(Script);
	if (Handler == nullptr || !Private::HasValidExecutionMode(Properties))
	{
		return false;
	}

	if (Private::AreSettingsEqual(*Handler, Properties))
	{
		return true;
	}

	const FVersionedNiagaraEmitter Emitter = Script.GetOuterEmitter();
	const bool bSourceChanged = Handler->SourceEmitterID != Properties.SourceEmitterID;
	const bool bCompileSettingsChanged = Handler->ExecutionMode != Properties.ExecutionMode || Handler->UpdateAttributeInitialValues != Properties.UpdateAttributeInitialValues;
	const FScopedTransaction Transaction(FNiagaraEditorUtilities::MakeEmitterObjectTransactionText(LOCTEXT("SetEventHandlerProperties", "Set event handler properties"), Emitter.Emitter, FText::FromName(Handler->SourceEventName)), bShouldTransact);
	Emitter.Emitter->Modify();
	Private::CopySettings(*Handler, Properties);
	if (bCompileSettingsChanged)
	{
		UNiagaraSystem::RequestCompileForEmitter(Emitter);
	}

	FProperty* ChangedProperty = bSourceChanged ? FNiagaraEventScriptProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FNiagaraEventScriptProperties, SourceEmitterID)) : FVersionedNiagaraEmitterData::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FVersionedNiagaraEmitterData, EventHandlerScriptProps));
	FPropertyChangedEvent PropertyChangedEvent(ChangedProperty, EPropertyChangeType::ValueSet);
	Emitter.Emitter->PostEditChangeVersionedProperty(PropertyChangedEvent, Emitter.Version);
	return true;
}

bool IsEventHandlerInherited(const UNiagaraScript& Script)
{
	return GetEventHandlerProperties(Script).IsValid() && Private::FindBaseEventHandler(Script) != nullptr;
}

bool ResetEventHandlerToBase(UNiagaraScript& Script, bool bShouldTransact)
{
	const FNiagaraEventScriptProperties* BaseHandler = Private::FindBaseEventHandler(Script);
	if (!GetEventHandlerProperties(Script).IsValid() || BaseHandler == nullptr)
	{
		return false;
	}

	const FVersionedNiagaraEmitter Emitter = Script.GetOuterEmitter();
	const FScopedTransaction Transaction(FNiagaraEditorUtilities::MakeEmitterObjectTransactionText(LOCTEXT("ResetEventHandlerToBase", "Reset event handler to base"), Emitter.Emitter, FText()), bShouldTransact);
	return SetEventHandlerProperties(Script, *BaseHandler, false);
}

}

#undef LOCTEXT_NAMESPACE
