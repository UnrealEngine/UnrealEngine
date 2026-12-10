// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** Whether an event or simulation stage script of the emitter is keyed by UsageId. */
	bool IsUsageIdTaken(const FVersionedNiagaraEmitterData& EmitterData, const FGuid& UsageId)
	{
		TArray<UNiagaraScript*> Scripts;
		EmitterData.GetScripts(Scripts, false);
		return Scripts.ContainsByPredicate([&UsageId](const UNiagaraScript* Script) { return Script != nullptr && Script->GetUsageId() == UsageId && (Script->GetUsage() == ENiagaraScriptUsage::ParticleEventScript || Script->GetUsage() == ENiagaraScriptUsage::ParticleSimulationStageScript); });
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

FNiagaraEventHandlerHandle CreateEventHandler(const FNiagaraEmitterHandle& EmitterHandle, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact, const FGuid& UsageId)
{
	const FVersionedNiagaraEmitter Emitter = EmitterHandle.GetInstance();
	FVersionedNiagaraEmitterData* EmitterData = EmitterHandle.GetEmitterData();
	UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	if (Emitter.Emitter == nullptr || Source == nullptr || Source->NodeGraph == nullptr || !Private::IsActiveEmitter(Emitter) || !Private::HasValidExecutionMode(Properties) || (UsageId.IsValid() && Private::IsUsageIdTaken(*EmitterData, UsageId)))
	{
		return {};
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
	Handler.Script->SetUsageId(UsageId.IsValid() ? UsageId : FGuid::NewGuid());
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
	return FNiagaraEventHandlerHandle(*Handler.Script);
}

bool RemoveEventHandler(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact)
{
	const TConstStructView<FNiagaraEventScriptProperties> Handler = EventHandler.GetProperties();
	if (!Handler.IsValid())
	{
		return false;
	}

	UNiagaraScript& Script = *Handler->Script;
	const FVersionedNiagaraEmitter Emitter = Script.GetOuterEmitter();
	FVersionedNiagaraEmitterData* EmitterData = Emitter.GetEmitterData();
	UNiagaraScriptSource* Source = EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	if (Source == nullptr || Source->NodeGraph == nullptr || IsEventHandlerInherited(EventHandler))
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

bool SetEventHandlerProperties(const FNiagaraEventHandlerHandle& EventHandler, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact)
{
	UNiagaraScript* Script = EventHandler.GetScript();
	FNiagaraEventScriptProperties* Handler = Script ? Private::FindEventHandler(*Script) : nullptr;
	if (Handler == nullptr || !Private::HasValidExecutionMode(Properties))
	{
		return false;
	}

	if (Private::AreSettingsEqual(*Handler, Properties))
	{
		return true;
	}

	const FVersionedNiagaraEmitter Emitter = Script->GetOuterEmitter();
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

bool IsEventHandlerInherited(const FNiagaraEventHandlerHandle& EventHandler)
{
	const UNiagaraScript* Script = EventHandler.GetScript();
	return Script != nullptr && Private::FindBaseEventHandler(*Script) != nullptr;
}

bool ResetEventHandlerToBase(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact)
{
	const UNiagaraScript* Script = EventHandler.GetScript();
	const FNiagaraEventScriptProperties* BaseHandler = Script ? Private::FindBaseEventHandler(*Script) : nullptr;
	if (BaseHandler == nullptr)
	{
		return false;
	}

	const FVersionedNiagaraEmitter Emitter = Script->GetOuterEmitter();
	const FScopedTransaction Transaction(FNiagaraEditorUtilities::MakeEmitterObjectTransactionText(LOCTEXT("ResetEventHandlerToBase", "Reset event handler to base"), Emitter.Emitter, FText()), bShouldTransact);
	return SetEventHandlerProperties(EventHandler, *BaseHandler, false);
}

}

#undef LOCTEXT_NAMESPACE
