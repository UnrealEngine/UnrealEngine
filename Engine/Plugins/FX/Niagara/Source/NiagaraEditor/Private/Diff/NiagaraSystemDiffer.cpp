// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraSystemDiffer.h"

#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraScriptDiffer.h"
#include "Diff/NiagaraStackDiffer.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraScript.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"

#define LOCTEXT_NAMESPACE "NiagaraSystemDiffer"

namespace NiagaraSystemDifferPrivate
{
	using namespace UE::Niagara::Diff;

	using FStackEntryMap = TMap<FStackKey, FNiagaraDiffEntry*>;

	const TSet<FName>& GetIgnoredSystemProperties()
	{
		static const TSet<FName> IgnoredProperties = { FName("ThumbnailImage") };
		return IgnoredProperties;
	}

	/** The source emitter is compared by name, as handle ids differ between systems. */
	const TSet<FName>& GetIgnoredEventHandlerProperties()
	{
		static const TSet<FName> IgnoredProperties = { GET_MEMBER_NAME_CHECKED(FNiagaraEventScriptProperties, SourceEmitterID) };
		return IgnoredProperties;
	}

	const TSet<FName>& GetIgnoredStatelessEmitterProperties()
	{
		static const TSet<FName> IgnoredProperties = { FName("Modules"), FName("RendererProperties") };
		return IgnoredProperties;
	}

	FText GetPositionText(int32 Index)
	{
		return FText::Format(LOCTEXT("PositionFormat", "#{0}"), Index + 1);
	}

	FText GetRendererLabel(const UNiagaraRendererProperties& Renderer)
	{
		return Renderer.GetWidgetDisplayName();
	}

	void AddMovedValues(FNiagaraDiffEntry& Entry, int32 OldIndex, int32 NewIndex)
	{
		Entry.Kind = ENiagaraDiffKind::Moved;
		Entry.OldValue = GetPositionText(OldIndex);
		Entry.NewValue = GetPositionText(NewIndex);
	}

	FNiagaraDiffEntry& FindOrAddStackEntry(FStackEntryMap& StackEntries, FNiagaraDiffEntry& Parent, ENiagaraScriptUsage Usage, const FGuid& UsageId)
	{
		const FStackKey Key(Usage, UsageId);
		if (FNiagaraDiffEntry** Existing = StackEntries.Find(Key))
		{
			return **Existing;
		}
		FNiagaraDiffEntry& StackEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::StackGroup, GetStackDisplayName(Usage));
		StackEntry.Locator.Usage = Usage;
		StackEntry.Locator.UsageId = UsageId;
		StackEntries.Add(Key, &StackEntry);
		return StackEntry;
	}

	void AssignEmitterHandleId(FNiagaraDiffEntry& Entry, const FGuid& EmitterHandleId)
	{
		Entry.Locator.EmitterHandleId = EmitterHandleId;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
		{
			AssignEmitterHandleId(*Child, EmitterHandleId);
		}
	}

	void AddStackDiffs(const FStackOwner& OldOwner, const FStackOwner& NewOwner, const FGuid& EmitterHandleId, FStackEntryMap& StackEntries, FNiagaraDiffEntry& Parent)
	{
		for (TPair<FStackKey, TArray<TSharedRef<FNiagaraDiffEntry>>>& StackModules : DiffStacks(OldOwner, NewOwner))
		{
			FNiagaraDiffEntry& StackEntry = FindOrAddStackEntry(StackEntries, Parent, StackModules.Key.Key, StackModules.Key.Value);
			for (TSharedRef<FNiagaraDiffEntry>& ModuleEntry : StackModules.Value)
			{
				AssignEmitterHandleId(*ModuleEntry, EmitterHandleId);
				StackEntry.AddChild(ModuleEntry);
			}
		}
	}

	void DiffRenderers(TConstArrayView<UNiagaraRendererProperties*> OldRenderers, TConstArrayView<UNiagaraRendererProperties*> NewRenderers, FNiagaraDiffEntry& Parent)
	{
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const UNiagaraRendererProperties* Renderer : OldRenderers)
		{
			OldIds.Add(Renderer ? Renderer->GetMergeId() : FGuid());
			OldKeys.Add(Renderer ? Renderer->GetClass()->GetPathName() : FString());
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const UNiagaraRendererProperties* Renderer : NewRenderers)
		{
			NewIds.Add(Renderer ? Renderer->GetMergeId() : FGuid());
			NewKeys.Add(Renderer ? Renderer->GetClass()->GetPathName() : FString());
		}
		FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);
		ComputeMoves(Match);

		FNiagaraDiffEntry& RenderersEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Renderer, LOCTEXT("Renderers", "Renderers"));
		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			UNiagaraRendererProperties* OldRenderer = OldRenderers[Pair.Key];
			UNiagaraRendererProperties* NewRenderer = NewRenderers[Pair.Value];
			if (OldRenderer == nullptr || NewRenderer == nullptr)
			{
				continue;
			}
			FNiagaraDiffEntry& RendererEntry = RenderersEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Renderer, GetRendererLabel(*NewRenderer));
			RendererEntry.Locator.RendererMergeId = NewRenderer->GetMergeId();
			RendererEntry.Locator.OldItemId = OldRenderer->GetMergeId() != NewRenderer->GetMergeId() ? OldRenderer->GetMergeId() : FGuid();
			if (Match.MovedNew.Contains(Pair.Value))
			{
				AddMovedValues(RendererEntry, Pair.Key, Pair.Value);
			}
			DiffObjects(OldRenderer, NewRenderer, {}, RendererEntry);
		}
		for (const int32 NewIndex : Match.Added)
		{
			if (NewRenderers[NewIndex] != nullptr)
			{
				RenderersEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::Renderer, GetRendererLabel(*NewRenderers[NewIndex])).Locator.RendererMergeId = NewRenderers[NewIndex]->GetMergeId();
			}
		}
		for (const int32 OldIndex : Match.Removed)
		{
			if (OldRenderers[OldIndex] != nullptr)
			{
				RenderersEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::Renderer, GetRendererLabel(*OldRenderers[OldIndex])).Locator.RendererMergeId = OldRenderers[OldIndex]->GetMergeId();
			}
		}
	}

	void DiffScratchPads(TConstArrayView<TObjectPtr<UNiagaraScript>> OldScripts, TConstArrayView<TObjectPtr<UNiagaraScript>> NewScripts, FNiagaraDiffEntry& Parent)
	{
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const UNiagaraScript* Script : OldScripts)
		{
			OldIds.Add(FGuid());
			OldKeys.Add(Script ? Script->GetName() : FString());
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const UNiagaraScript* Script : NewScripts)
		{
			NewIds.Add(FGuid());
			NewKeys.Add(Script ? Script->GetName() : FString());
		}
		const FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);

		FNiagaraDiffEntry& ScratchPadsEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::ScratchPad, LOCTEXT("ScratchPads", "Scratch Pad Scripts"));
		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			UNiagaraScript& OldScript = *OldScripts[Pair.Key];
			UNiagaraScript& NewScript = *NewScripts[Pair.Value];
			FNiagaraDiffEntry& Entry = ScratchPadsEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::ScratchPad, FText::FromString(NewScript.GetName()));
			const TSharedRef<FNiagaraDiffEntry> ScriptRoot = DiffScriptVersions(OldScript, OldScript.GetExposedVersion().VersionGuid, NewScript, NewScript.GetExposedVersion().VersionGuid);
			for (const TSharedRef<FNiagaraDiffEntry>& ScriptChild : ScriptRoot->Children)
			{
				Entry.AddChild(ScriptChild);
			}
		}
		for (const int32 NewIndex : Match.Added)
		{
			ScratchPadsEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::ScratchPad, FText::FromString(NewKeys[NewIndex]));
		}
		for (const int32 OldIndex : Match.Removed)
		{
			ScratchPadsEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::ScratchPad, FText::FromString(OldKeys[OldIndex]));
		}
	}

	FText GetEventHandlerLabel(const FNiagaraEventScriptProperties& EventHandler)
	{
		return FText::Format(LOCTEXT("EventHandlerFormat", "Event Handler: {0}"), FText::FromName(EventHandler.SourceEventName));
	}

	FText GetEventSourceEmitterText(const UNiagaraSystem& System, const FNiagaraEventScriptProperties& EventHandler)
	{
		const FNiagaraEmitterHandle* Handle = System.GetEmitterHandles().FindByPredicate([&EventHandler](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EventHandler.SourceEmitterID; });
		if (Handle != nullptr)
		{
			return FText::FromName(Handle->GetName());
		}
		return EventHandler.SourceEmitterID.IsValid() ? FText::Format(LOCTEXT("EventSourceMissing", "Missing emitter {0}"), FText::FromString(EventHandler.SourceEmitterID.ToString(EGuidFormats::Short))) : LOCTEXT("EventSourceSelf", "None");
	}

	void DiffEventHandlers(const UNiagaraSystem& OldSystem, const FVersionedNiagaraEmitter& OldEmitter, const UNiagaraSystem& NewSystem, const FVersionedNiagaraEmitter& NewEmitter, FStackEntryMap& StackEntries, FNiagaraDiffEntry& Parent)
	{
		TConstArrayView<FNiagaraEventScriptProperties> OldHandlers = OldEmitter.GetEmitterData()->GetEventHandlers();
		TConstArrayView<FNiagaraEventScriptProperties> NewHandlers = NewEmitter.GetEmitterData()->GetEventHandlers();

		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const FNiagaraEventScriptProperties& Handler : OldHandlers)
		{
			OldIds.Add(Handler.Script ? Handler.Script->GetUsageId() : FGuid());
			OldKeys.Add(Handler.SourceEventName.ToString());
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const FNiagaraEventScriptProperties& Handler : NewHandlers)
		{
			NewIds.Add(Handler.Script ? Handler.Script->GetUsageId() : FGuid());
			NewKeys.Add(Handler.SourceEventName.ToString());
		}
		const FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);

		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const FNiagaraEventScriptProperties& OldHandler = OldHandlers[Pair.Key];
			const FNiagaraEventScriptProperties& NewHandler = NewHandlers[Pair.Value];
			FNiagaraDiffEntry& HandlerEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::EventHandler, GetEventHandlerLabel(NewHandler));
			HandlerEntry.Locator.Usage = ENiagaraScriptUsage::ParticleEventScript;
			HandlerEntry.Locator.UsageId = NewIds[Pair.Value];
			HandlerEntry.Locator.OldItemId = OldIds[Pair.Key] != NewIds[Pair.Value] ? OldIds[Pair.Key] : FGuid();
			DiffProperties(FNiagaraEventScriptProperties::StaticStruct(), &OldHandler, OldEmitter.Emitter, &NewHandler, NewEmitter.Emitter, GetIgnoredEventHandlerProperties(), HandlerEntry);
			const FText OldSourceText = GetEventSourceEmitterText(OldSystem, OldHandler);
			const FText NewSourceText = GetEventSourceEmitterText(NewSystem, NewHandler);
			if (!OldSourceText.EqualTo(NewSourceText))
			{
				HandlerEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("EventSourceEmitterLabel", "Source Emitter"), OldSourceText, NewSourceText).Locator.Setting = ENiagaraDiffSetting::EventSourceEmitter;
			}
			StackEntries.Add(FStackKey(ENiagaraScriptUsage::ParticleEventScript, NewIds[Pair.Value]), &HandlerEntry);
		}
		for (const int32 NewIndex : Match.Added)
		{
			FNiagaraDiffEntry& HandlerEntry = Parent.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::EventHandler, GetEventHandlerLabel(NewHandlers[NewIndex]));
			HandlerEntry.Locator.Usage = ENiagaraScriptUsage::ParticleEventScript;
			HandlerEntry.Locator.UsageId = NewIds[NewIndex];
			StackEntries.Add(FStackKey(ENiagaraScriptUsage::ParticleEventScript, NewIds[NewIndex]), &HandlerEntry);
		}
		for (const int32 OldIndex : Match.Removed)
		{
			FNiagaraDiffEntry& HandlerEntry = Parent.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::EventHandler, GetEventHandlerLabel(OldHandlers[OldIndex]));
			HandlerEntry.Locator.Usage = ENiagaraScriptUsage::ParticleEventScript;
			HandlerEntry.Locator.UsageId = OldIds[OldIndex];
			StackEntries.Add(FStackKey(ENiagaraScriptUsage::ParticleEventScript, OldIds[OldIndex]), &HandlerEntry);
		}
	}

	FText GetSimulationStageLabel(const UNiagaraSimulationStageBase& SimulationStage)
	{
		return FText::Format(LOCTEXT("SimulationStageFormat", "Simulation Stage: {0}"), FText::FromName(SimulationStage.SimulationStageName));
	}

	void DiffSimulationStages(const FVersionedNiagaraEmitter& OldEmitter, const FVersionedNiagaraEmitter& NewEmitter, FStackEntryMap& StackEntries, FNiagaraDiffEntry& Parent)
	{
		TConstArrayView<UNiagaraSimulationStageBase*> OldStages = OldEmitter.GetEmitterData()->GetSimulationStages();
		TConstArrayView<UNiagaraSimulationStageBase*> NewStages = NewEmitter.GetEmitterData()->GetSimulationStages();

		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const UNiagaraSimulationStageBase* Stage : OldStages)
		{
			OldIds.Add(Stage && Stage->Script ? Stage->Script->GetUsageId() : FGuid());
			OldKeys.Add(Stage ? Stage->SimulationStageName.ToString() : FString());
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const UNiagaraSimulationStageBase* Stage : NewStages)
		{
			NewIds.Add(Stage && Stage->Script ? Stage->Script->GetUsageId() : FGuid());
			NewKeys.Add(Stage ? Stage->SimulationStageName.ToString() : FString());
		}
		FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);
		ComputeMoves(Match);

		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const UNiagaraSimulationStageBase* OldStage = OldStages[Pair.Key];
			const UNiagaraSimulationStageBase* NewStage = NewStages[Pair.Value];
			if (OldStage == nullptr || NewStage == nullptr)
			{
				continue;
			}
			FNiagaraDiffEntry& StageEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::SimulationStage, GetSimulationStageLabel(*NewStage));
			StageEntry.Locator.Usage = ENiagaraScriptUsage::ParticleSimulationStageScript;
			StageEntry.Locator.UsageId = NewIds[Pair.Value];
			StageEntry.Locator.OldItemId = OldIds[Pair.Key] != NewIds[Pair.Value] ? OldIds[Pair.Key] : FGuid();
			if (Match.MovedNew.Contains(Pair.Value))
			{
				AddMovedValues(StageEntry, Pair.Key, Pair.Value);
			}
			DiffObjects(OldStage, NewStage, {}, StageEntry);
			StackEntries.Add(FStackKey(ENiagaraScriptUsage::ParticleSimulationStageScript, NewIds[Pair.Value]), &StageEntry);
		}
		for (const int32 NewIndex : Match.Added)
		{
			if (NewStages[NewIndex] != nullptr)
			{
				FNiagaraDiffEntry& StageEntry = Parent.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::SimulationStage, GetSimulationStageLabel(*NewStages[NewIndex]));
				StageEntry.Locator.Usage = ENiagaraScriptUsage::ParticleSimulationStageScript;
				StageEntry.Locator.UsageId = NewIds[NewIndex];
				StackEntries.Add(FStackKey(ENiagaraScriptUsage::ParticleSimulationStageScript, NewIds[NewIndex]), &StageEntry);
			}
		}
		for (const int32 OldIndex : Match.Removed)
		{
			if (OldStages[OldIndex] != nullptr)
			{
				FNiagaraDiffEntry& StageEntry = Parent.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::SimulationStage, GetSimulationStageLabel(*OldStages[OldIndex]));
				StageEntry.Locator.Usage = ENiagaraScriptUsage::ParticleSimulationStageScript;
				StageEntry.Locator.UsageId = OldIds[OldIndex];
				StackEntries.Add(FStackKey(ENiagaraScriptUsage::ParticleSimulationStageScript, OldIds[OldIndex]), &StageEntry);
			}
		}
	}

	FText GetParentText(const FVersionedNiagaraEmitter& Parent)
	{
		if (Parent.Emitter == nullptr)
		{
			return LOCTEXT("NoParent", "None");
		}
		const FVersionedNiagaraEmitterData* ParentData = Parent.GetEmitterData();
		if (ParentData == nullptr)
		{
			return FText::FromString(Parent.Emitter->GetPathName());
		}
		return FText::Format(LOCTEXT("ParentFormat", "{0} v{1}.{2}"), FText::FromString(Parent.Emitter->GetPathName()), ParentData->Version.MajorVersion, ParentData->Version.MinorVersion);
	}

	void DiffStandardEmitter(UNiagaraSystem& OldSystem, const FNiagaraEmitterHandle& OldHandle, UNiagaraSystem& NewSystem, const FNiagaraEmitterHandle& NewHandle, FNiagaraDiffEntry& EmitterEntry)
	{
		const FVersionedNiagaraEmitter OldEmitter = OldHandle.GetInstance();
		const FVersionedNiagaraEmitter NewEmitter = NewHandle.GetInstance();
		FVersionedNiagaraEmitterData* OldData = OldEmitter.GetEmitterData();
		FVersionedNiagaraEmitterData* NewData = NewEmitter.GetEmitterData();
		if (OldData == nullptr || NewData == nullptr)
		{
			return;
		}

		FNiagaraDiffEntry& PropertiesEntry = EmitterEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Property, LOCTEXT("EmitterProperties", "Emitter Properties"));
		DiffProperties(FVersionedNiagaraEmitterData::StaticStruct(), OldData, OldEmitter.Emitter, NewData, NewEmitter.Emitter, {}, PropertiesEntry);

		const FText OldParentText = GetParentText(OldData->GetParent());
		const FText NewParentText = GetParentText(NewData->GetParent());
		if (!OldParentText.EqualTo(NewParentText))
		{
			PropertiesEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("ParentLabel", "Parent Emitter"), OldParentText, NewParentText).bCosmetic = true;
		}

		FStackEntryMap StackEntries;
		for (const ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::EmitterSpawnScript, ENiagaraScriptUsage::EmitterUpdateScript, ENiagaraScriptUsage::ParticleSpawnScript, ENiagaraScriptUsage::ParticleUpdateScript })
		{
			FindOrAddStackEntry(StackEntries, EmitterEntry, Usage, FGuid());
		}
		DiffEventHandlers(OldSystem, OldEmitter, NewSystem, NewEmitter, StackEntries, EmitterEntry);
		DiffSimulationStages(OldEmitter, NewEmitter, StackEntries, EmitterEntry);

		AddStackDiffs(FStackOwner::FromEmitter(&OldSystem, OldEmitter), FStackOwner::FromEmitter(&NewSystem, NewEmitter), NewHandle.GetId(), StackEntries, EmitterEntry);

		DiffRenderers(OldData->GetRenderers(), NewData->GetRenderers(), EmitterEntry);

		static const TArray<TObjectPtr<UNiagaraScript>> NoScripts;
		DiffScratchPads(OldData->ScratchPads ? OldData->ScratchPads->Scripts : NoScripts, NewData->ScratchPads ? NewData->ScratchPads->Scripts : NoScripts, EmitterEntry);
	}

	void DiffStatelessEmitter(const UNiagaraStatelessEmitter* OldEmitter, const UNiagaraStatelessEmitter* NewEmitter, FNiagaraDiffEntry& EmitterEntry)
	{
		if (OldEmitter == nullptr || NewEmitter == nullptr)
		{
			return;
		}

		FNiagaraDiffEntry& PropertiesEntry = EmitterEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Property, LOCTEXT("EmitterProperties", "Emitter Properties"));
		DiffObjects(OldEmitter, NewEmitter, GetIgnoredStatelessEmitterProperties(), PropertiesEntry);

		TConstArrayView<TObjectPtr<UNiagaraStatelessModule>> OldModules = OldEmitter->GetModules();
		TConstArrayView<TObjectPtr<UNiagaraStatelessModule>> NewModules = NewEmitter->GetModules();
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const UNiagaraStatelessModule* Module : OldModules)
		{
			OldIds.Add(Module ? Module->GetMergeId() : FGuid());
			OldKeys.Add(Module ? Module->GetClass()->GetPathName() : FString());
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const UNiagaraStatelessModule* Module : NewModules)
		{
			NewIds.Add(Module ? Module->GetMergeId() : FGuid());
			NewKeys.Add(Module ? Module->GetClass()->GetPathName() : FString());
		}
		FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);
		ComputeMoves(Match);

		FNiagaraDiffEntry& ModulesEntry = EmitterEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::StackGroup, LOCTEXT("StatelessModules", "Modules"));
		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const UNiagaraStatelessModule* OldModule = OldModules[Pair.Key];
			const UNiagaraStatelessModule* NewModule = NewModules[Pair.Value];
			if (OldModule == nullptr || NewModule == nullptr)
			{
				continue;
			}
			FNiagaraDiffEntry& ModuleEntry = ModulesEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::StatelessModule, NewModule->GetClass()->GetDisplayNameText());
			ModuleEntry.Locator.StatelessModuleMergeId = NewIds[Pair.Value];
			ModuleEntry.Locator.OldItemId = OldIds[Pair.Key] != NewIds[Pair.Value] ? OldIds[Pair.Key] : FGuid();
			if (Match.MovedNew.Contains(Pair.Value))
			{
				AddMovedValues(ModuleEntry, Pair.Key, Pair.Value);
			}
			DiffObjects(OldModule, NewModule, {}, ModuleEntry);
		}
		for (const int32 NewIndex : Match.Added)
		{
			if (NewModules[NewIndex] != nullptr)
			{
				ModulesEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::StatelessModule, NewModules[NewIndex]->GetClass()->GetDisplayNameText()).Locator.StatelessModuleMergeId = NewIds[NewIndex];
			}
		}
		for (const int32 OldIndex : Match.Removed)
		{
			if (OldModules[OldIndex] != nullptr)
			{
				ModulesEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::StatelessModule, OldModules[OldIndex]->GetClass()->GetDisplayNameText()).Locator.StatelessModuleMergeId = OldIds[OldIndex];
			}
		}

		DiffRenderers(OldEmitter->GetRenderers(), NewEmitter->GetRenderers(), EmitterEntry);
	}

	void DiffEmitterHandles(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem, FNiagaraDiffEntry& Parent)
	{
		const TArray<FNiagaraEmitterHandle>& OldHandles = OldSystem.GetEmitterHandles();
		const TArray<FNiagaraEmitterHandle>& NewHandles = NewSystem.GetEmitterHandles();

		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const FNiagaraEmitterHandle& Handle : OldHandles)
		{
			OldIds.Add(Handle.GetId());
			OldKeys.Add(Handle.GetName().ToString());
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const FNiagaraEmitterHandle& Handle : NewHandles)
		{
			NewIds.Add(Handle.GetId());
			NewKeys.Add(Handle.GetName().ToString());
		}
		FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);
		ComputeMoves(Match);

		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const FNiagaraEmitterHandle& OldHandle = OldHandles[Pair.Key];
			const FNiagaraEmitterHandle& NewHandle = NewHandles[Pair.Value];

			FNiagaraDiffEntry& EmitterEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Emitter, FText::FromName(NewHandle.GetName()));
			EmitterEntry.Locator.EmitterHandleId = NewHandle.GetId();
			EmitterEntry.Locator.OldItemId = OldHandle.GetId() != NewHandle.GetId() ? OldHandle.GetId() : FGuid();
			if (Match.MovedNew.Contains(Pair.Value))
			{
				AddMovedValues(EmitterEntry, Pair.Key, Pair.Value);
			}

			if (OldHandle.GetName() != NewHandle.GetName())
			{
				EmitterEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("EmitterNameLabel", "Name"), FText::FromName(OldHandle.GetName()), FText::FromName(NewHandle.GetName())).Locator.Setting = ENiagaraDiffSetting::EmitterName;
			}
			if (OldHandle.GetIsEnabled() != NewHandle.GetIsEnabled())
			{
				EmitterEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("EmitterEnabledLabel", "Enabled"), BoolToText(OldHandle.GetIsEnabled()), BoolToText(NewHandle.GetIsEnabled())).Locator.Setting = ENiagaraDiffSetting::EmitterEnabled;
			}
			if (OldHandle.GetEmitterMode() != NewHandle.GetEmitterMode())
			{
				EmitterEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("EmitterModeLabel", "Emitter Mode"), UEnum::GetDisplayValueAsText(OldHandle.GetEmitterMode()), UEnum::GetDisplayValueAsText(NewHandle.GetEmitterMode())).Locator.Setting = ENiagaraDiffSetting::EmitterMode;
				continue;
			}

			if (NewHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless)
			{
				DiffStatelessEmitter(OldHandle.GetStatelessEmitter(), NewHandle.GetStatelessEmitter(), EmitterEntry);
			}
			else
			{
				DiffStandardEmitter(OldSystem, OldHandle, NewSystem, NewHandle, EmitterEntry);
			}
		}
		for (const int32 NewIndex : Match.Added)
		{
			FNiagaraDiffEntry& Entry = Parent.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::Emitter, FText::FromName(NewHandles[NewIndex].GetName()));
			Entry.Locator.EmitterHandleId = NewHandles[NewIndex].GetId();
		}
		for (const int32 OldIndex : Match.Removed)
		{
			Parent.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::Emitter, FText::FromName(OldHandles[OldIndex].GetName())).Locator.EmitterHandleId = OldHandles[OldIndex].GetId();
		}
	}

	void DiffUserParameters(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem, FNiagaraDiffEntry& Parent)
	{
		const FNiagaraUserRedirectionParameterStore& OldStore = OldSystem.GetExposedParameters();
		const FNiagaraUserRedirectionParameterStore& NewStore = NewSystem.GetExposedParameters();
		TArray<FNiagaraVariable> OldParameters;
		TArray<FNiagaraVariable> NewParameters;
		OldStore.GetUserParameters(OldParameters);
		NewStore.GetUserParameters(NewParameters);
		OldParameters.Sort([](const FNiagaraVariable& A, const FNiagaraVariable& B) { return A.GetName().LexicalLess(B.GetName()); });
		NewParameters.Sort([](const FNiagaraVariable& A, const FNiagaraVariable& B) { return A.GetName().LexicalLess(B.GetName()); });

		FNiagaraDiffEntry& ParametersEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::UserParameter, LOCTEXT("UserParameters", "User Parameters"));
		for (const FNiagaraVariable& NewParameter : NewParameters)
		{
			const FText Label = FText::FromName(NewParameter.GetName());
			const FNiagaraVariable* OldParameter = OldParameters.FindByPredicate([&NewParameter](const FNiagaraVariable& Candidate) { return Candidate.GetName() == NewParameter.GetName(); });
			if (OldParameter == nullptr)
			{
				ParametersEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::UserParameter, Label).NewValue = NewParameter.GetType().GetNameText();
				continue;
			}
			if (OldParameter->GetType() != NewParameter.GetType())
			{
				ParametersEntry.AddChange(ENiagaraDiffCategory::UserParameter, Label, OldParameter->GetType().GetNameText(), NewParameter.GetType().GetNameText());
				continue;
			}

			if (NewParameter.GetType().IsDataInterface())
			{
				FNiagaraDiffEntry& Entry = ParametersEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::UserParameter, Label);
				DiffObjects(OldStore.GetDataInterface(*OldParameter), NewStore.GetDataInterface(NewParameter), {}, Entry);
			}
			else if (NewParameter.GetType().IsUObject())
			{
				const UObject* OldObject = OldStore.GetUObject(*OldParameter);
				const UObject* NewObject = NewStore.GetUObject(NewParameter);
				const bool bAreSameClassInstances = OldObject && NewObject && !OldObject->IsAsset() && !NewObject->IsAsset() && OldObject->GetClass() == NewObject->GetClass();
				if (bAreSameClassInstances)
				{
					// Instances only show their class name, so their properties carry the difference.
					FNiagaraDiffEntry& Entry = ParametersEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::UserParameter, Label);
					DiffObjects(OldObject, NewObject, {}, Entry);
				}
				else
				{
					const FText OldText = ObjectToText(OldObject);
					const FText NewText = ObjectToText(NewObject);
					if (!OldText.EqualTo(NewText))
					{
						ParametersEntry.AddChange(ENiagaraDiffCategory::UserParameter, Label, OldText, NewText);
					}
				}
			}
			else
			{
				const uint8* OldData = OldStore.GetParameterData(*OldParameter);
				const uint8* NewData = NewStore.GetParameterData(NewParameter);
				if (OldData && NewData && FMemory::Memcmp(OldData, NewData, NewParameter.GetSizeInBytes()) != 0)
				{
					FNiagaraVariable OldValue(*OldParameter);
					FNiagaraVariable NewValue(NewParameter);
					OldValue.SetData(OldData);
					NewValue.SetData(NewData);
					ParametersEntry.AddChange(ENiagaraDiffCategory::UserParameter, Label, VariableValueToText(OldValue), VariableValueToText(NewValue));
				}
			}
		}
		for (const FNiagaraVariable& OldParameter : OldParameters)
		{
			if (!NewParameters.ContainsByPredicate([&OldParameter](const FNiagaraVariable& Candidate) { return Candidate.GetName() == OldParameter.GetName(); }))
			{
				ParametersEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::UserParameter, FText::FromName(OldParameter.GetName())).OldValue = OldParameter.GetType().GetNameText();
			}
		}
	}
}

namespace UE::Niagara::Diff
{
	TSharedRef<FNiagaraDiffEntry> DiffSystems(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem)
	{
		using namespace NiagaraSystemDifferPrivate;

		TSharedRef<FNiagaraDiffEntry> Root = MakeShared<FNiagaraDiffEntry>(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Root, FText::FromString(NewSystem.GetName()));

		FNiagaraDiffEntry& SystemEntry = Root->AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::System, LOCTEXT("System", "System"));
		FNiagaraDiffEntry& PropertiesEntry = SystemEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Property, LOCTEXT("SystemProperties", "System Properties"));
		DiffObjects(&OldSystem, &NewSystem, GetIgnoredSystemProperties(), PropertiesEntry);
		DiffUserParameters(OldSystem, NewSystem, SystemEntry);

		FStackEntryMap StackEntries;
		FindOrAddStackEntry(StackEntries, SystemEntry, ENiagaraScriptUsage::SystemSpawnScript, FGuid());
		FindOrAddStackEntry(StackEntries, SystemEntry, ENiagaraScriptUsage::SystemUpdateScript, FGuid());
		AddStackDiffs(FStackOwner::FromSystem(OldSystem), FStackOwner::FromSystem(NewSystem), FGuid(), StackEntries, SystemEntry);
		DiffScratchPads(OldSystem.ScratchPadScripts, NewSystem.ScratchPadScripts, SystemEntry);

		DiffEmitterHandles(OldSystem, NewSystem, *Root);

		Root->PruneEmptyContainers();
		return Root;
	}
}

#undef LOCTEXT_NAMESPACE
