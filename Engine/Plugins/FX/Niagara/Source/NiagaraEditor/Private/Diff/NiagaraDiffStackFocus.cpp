// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffStackFocus.h"

#include "Diff/NiagaraDiffTypes.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystemEditorData.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackEmitterSettingsGroup.h"
#include "ViewModels/Stack/NiagaraStackEventScriptItemGroup.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackItem.h"
#include "IDetailTreeNode.h"
#include "PropertyHandle.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackPropertyRow.h"
#include "ViewModels/Stack/NiagaraStackRendererItem.h"
#include "ViewModels/Stack/NiagaraStackSimulationStageGroup.h"
#include "ViewModels/Stack/NiagaraStackSystemPropertiesItem.h"
#include "ViewModels/Stack/NiagaraStackSystemSettingsGroup.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

namespace NiagaraDiffStackFocusPrivate
{
	template<typename EntryType>
	EntryType* FindDescendant(UNiagaraStackEntry& Root, TFunctionRef<bool(EntryType&)> Predicate)
	{
		TArray<EntryType*> Candidates;
		Root.GetUnfilteredChildrenOfType(Candidates, true);
		for (EntryType* Candidate : Candidates)
		{
			if (Predicate(*Candidate))
			{
				return Candidate;
			}
		}
		return nullptr;
	}

	/** Property rows take their label from the details node rather than the stack entry. */
	FString GetRowDisplayName(const UNiagaraStackEntry& Entry)
	{
		if (const UNiagaraStackPropertyRow* PropertyRow = Cast<UNiagaraStackPropertyRow>(&Entry))
		{
			TSharedPtr<IPropertyHandle> PropertyHandle = PropertyRow->GetDetailTreeNode()->CreatePropertyHandle();
			if (PropertyHandle.IsValid() && PropertyHandle->IsValidHandle())
			{
				return PropertyHandle->GetPropertyDisplayName().ToString();
			}
			return PropertyRow->GetDetailTreeNode()->GetNodeName().ToString();
		}
		return Entry.GetDisplayName().ToString();
	}

	bool HasDisplayName(const UNiagaraStackEntry& Entry, const FString& Name)
	{
		return !Name.IsEmpty() && GetRowDisplayName(Entry) == Name;
	}

	UNiagaraStackEntry* FindNamedDescendant(UNiagaraStackEntry& Root, const FString& Name)
	{
		return Name.IsEmpty() ? nullptr : FindDescendant<UNiagaraStackEntry>(Root, [&Name](UNiagaraStackEntry& Candidate) { return HasDisplayName(Candidate, Name); });
	}

	UNiagaraStackEntry* FindSectionEntry(UNiagaraStackEntry& OwnerRoot, const FNiagaraDiffStackFocus& Focus)
	{
		switch (Focus.Section)
		{
			case ENiagaraDiffStackSection::SystemProperties:
				return FindDescendant<UNiagaraStackSystemPropertiesItem>(OwnerRoot, [](UNiagaraStackSystemPropertiesItem&) { return true; });
			case ENiagaraDiffStackSection::UserParameters:
				return FindDescendant<UNiagaraStackSystemUserParametersGroup>(OwnerRoot, [](UNiagaraStackSystemUserParametersGroup&) { return true; });
			case ENiagaraDiffStackSection::EmitterProperties:
				return FindDescendant<UNiagaraStackEmitterPropertiesItem>(OwnerRoot, [](UNiagaraStackEmitterPropertiesItem&) { return true; });
			case ENiagaraDiffStackSection::EventHandler:
				return FindDescendant<UNiagaraStackEventScriptItemGroup>(OwnerRoot, [&Focus](UNiagaraStackEventScriptItemGroup& Candidate) { return Candidate.GetScriptUsageId() == Focus.SectionUsageId; });
			case ENiagaraDiffStackSection::SimulationStage:
				return FindDescendant<UNiagaraStackSimulationStageGroup>(OwnerRoot, [&Focus](UNiagaraStackSimulationStageGroup& Candidate) { return Candidate.GetScriptUsageId() == Focus.SectionUsageId; });
			default:
				return nullptr;
		}
	}
}

FString FNiagaraDiffStackFocus::ToString() const
{
	return FString::Printf(TEXT("emitter '%s' (%s), module '%s' (%s), renderer %s, input '%s'%s"), *EmitterName, *EmitterHandleId.ToString(), *ModuleName, *ModuleNodeGuid.ToString(), *RendererMergeId.ToString(), *InputName, bTargetsSystem ? TEXT(", system") : TEXT(""));
}

namespace UE::Niagara::Diff
{
	TSharedRef<FNiagaraSystemViewModel> CreateDiffSystemViewModel(UNiagaraSystem& System, bool bIsReadOnly)
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanModifyEmittersFromTimeline = false;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.bIsReadOnly = bIsReadOnly;
		// Emitter diffs show each emitter in a placeholder system, which the emitter editor edits in emitter asset mode.
		const UNiagaraSystemEditorData* EditorData = Cast<UNiagaraSystemEditorData>(System.GetEditorData());
		Options.EditMode = EditorData && EditorData->GetOwningSystemIsPlaceholder() ? ENiagaraSystemViewModelEditMode::EmitterAsset : ENiagaraSystemViewModelEditMode::SystemAsset;
		// A fresh id keeps this view's messages apart from an editor open on the same asset.
		Options.MessageLogGuid = FGuid::NewGuid();

		TSharedRef<FNiagaraSystemViewModel> ViewModel = MakeShared<FNiagaraSystemViewModel>();
		ViewModel->Initialize(System, Options);
		return ViewModel;
	}

	FNiagaraDiffStackFocus MakeStackFocus(TConstArrayView<const FNiagaraDiffEntry*> RootFirstChain)
	{
		FNiagaraDiffStackFocus Focus;
		if (RootFirstChain.IsEmpty())
		{
			return Focus;
		}

		// Scratch pad internals have no stack rows, and their labels could match unrelated ones, so focus the owner instead.
		const int32 ScratchPadIndex = RootFirstChain.IndexOfByPredicate([](const FNiagaraDiffEntry* Link) { return Link->Category == ENiagaraDiffCategory::ScratchPad; });
		if (ScratchPadIndex != INDEX_NONE)
		{
			return MakeStackFocus(RootFirstChain.Left(ScratchPadIndex));
		}

		const FNiagaraDiffEntry& Leaf = *RootFirstChain.Last();
		Focus.EmitterHandleId = Leaf.Locator.EmitterHandleId;
		Focus.ModuleNodeGuid = Leaf.Locator.ModuleNodeGuid;
		Focus.RendererMergeId = Leaf.Locator.RendererMergeId;
		Focus.bTargetsSystem = RootFirstChain[0]->Category == ENiagaraDiffCategory::System;
		if ((Leaf.Category == ENiagaraDiffCategory::Property || Leaf.Category == ENiagaraDiffCategory::UserParameter) && RootFirstChain.Num() > 2)
		{
			// Nested property labels look like "Material Parameters.Parameters[3].Inline Value"; the stack row is the top-level property.
			FString PropertyName = Leaf.Label.ToString();
			const int32 SeparatorIndex = PropertyName.GetCharArray().IndexOfByPredicate([](TCHAR Character) { return Character == TEXT('.') || Character == TEXT('['); });
			if (SeparatorIndex != INDEX_NONE)
			{
				PropertyName.LeftInline(SeparatorIndex);
			}
			Focus.PropertyName = MoveTemp(PropertyName);
		}

		for (int32 ChainIndex = 0; ChainIndex < RootFirstChain.Num(); ++ChainIndex)
		{
			const FNiagaraDiffEntry& Link = *RootFirstChain[ChainIndex];
			const ENiagaraDiffCategory ParentCategory = ChainIndex > 0 ? RootFirstChain[ChainIndex - 1]->Category : ENiagaraDiffCategory::Root;
			if (Link.Category == ENiagaraDiffCategory::Emitter)
			{
				Focus.EmitterName = Link.Label.ToString();
			}
			else if (Link.Category == ENiagaraDiffCategory::UserParameter && ParentCategory == ENiagaraDiffCategory::System)
			{
				Focus.Section = ENiagaraDiffStackSection::UserParameters;
			}
			else if (Link.Category == ENiagaraDiffCategory::UserParameter && ParentCategory == ENiagaraDiffCategory::UserParameter)
			{
				// DI parameters nest property changes below this, names may contain dots, and the panel omits the namespace.
				Focus.PropertyName = Link.Label.ToString();
				Focus.PropertyName.RemoveFromStart(TEXT("User."));
			}
			else if (Link.Category == ENiagaraDiffCategory::Property && ParentCategory == ENiagaraDiffCategory::System)
			{
				Focus.Section = ENiagaraDiffStackSection::SystemProperties;
			}
			else if (Link.Category == ENiagaraDiffCategory::Property && ParentCategory == ENiagaraDiffCategory::Emitter)
			{
				Focus.Section = ENiagaraDiffStackSection::EmitterProperties;
			}
			else if (Link.Category == ENiagaraDiffCategory::EventHandler || Link.Category == ENiagaraDiffCategory::SimulationStage)
			{
				Focus.Section = Link.Category == ENiagaraDiffCategory::EventHandler ? ENiagaraDiffStackSection::EventHandler : ENiagaraDiffStackSection::SimulationStage;
				Focus.SectionUsageId = Link.Locator.UsageId;
			}
			else if (Link.Category == ENiagaraDiffCategory::Module || Link.Category == ENiagaraDiffCategory::StatelessModule)
			{
				Focus.ModuleName = Link.Label.ToString();
				// Module-level properties such as Enabled or Version live on the module header, so they keep the module as the target.
				if (RootFirstChain.IsValidIndex(ChainIndex + 1))
				{
					const FNiagaraDiffEntry& UnderModule = *RootFirstChain[ChainIndex + 1];
					if (UnderModule.Category == ENiagaraDiffCategory::Input)
					{
						Focus.InputName = UnderModule.Locator.InputPath;
					}
					else if (Link.Category == ENiagaraDiffCategory::StatelessModule)
					{
						Focus.InputName = UnderModule.Label.ToString();
					}
				}
			}
		}

		// Inside a module, property changes are either module-level (header) or already carried as the input name.
		if (!Focus.ModuleName.IsEmpty())
		{
			Focus.PropertyName.Reset();
		}
		return Focus;
	}

	TSharedPtr<FNiagaraEmitterHandleViewModel> FindFocusEmitterHandle(FNiagaraSystemViewModel& SystemViewModel, const FNiagaraDiffStackFocus& Focus)
	{
		if (Focus.bTargetsSystem)
		{
			return nullptr;
		}

		TSharedPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel = SystemViewModel.GetEmitterHandleViewModelById(Focus.EmitterHandleId);
		if (!EmitterHandleViewModel.IsValid())
		{
			for (const TSharedRef<FNiagaraEmitterHandleViewModel>& Candidate : SystemViewModel.GetEmitterHandleViewModels())
			{
				if (Candidate->GetNameText().ToString() == Focus.EmitterName)
				{
					EmitterHandleViewModel = Candidate;
					break;
				}
			}
		}
		return EmitterHandleViewModel;
	}

	UNiagaraStackEntry* FindFocusOwnerRoot(FNiagaraSystemViewModel& SystemViewModel, const FNiagaraDiffStackFocus& Focus)
	{
		if (Focus.bTargetsSystem)
		{
			return SystemViewModel.GetSystemStackViewModel()->GetRootEntry();
		}

		const TSharedPtr<FNiagaraEmitterHandleViewModel> EmitterHandleViewModel = FindFocusEmitterHandle(SystemViewModel, Focus);
		return EmitterHandleViewModel.IsValid() ? EmitterHandleViewModel->GetEmitterStackViewModel()->GetRootEntry() : nullptr;
	}

	bool HasRowNamed(UNiagaraStackEntry& Root, const FString& Name)
	{
		return NiagaraDiffStackFocusPrivate::FindNamedDescendant(Root, Name) != nullptr;
	}

	UNiagaraStackEntry* FindFocusRow(UNiagaraStackEntry& OwnerRoot, const FNiagaraDiffStackFocus& Focus)
	{
		using namespace NiagaraDiffStackFocusPrivate;

		if (Focus.RendererMergeId.IsValid())
		{
			UNiagaraStackRendererItem* Renderer = FindDescendant<UNiagaraStackRendererItem>(OwnerRoot, [&Focus](UNiagaraStackRendererItem& Candidate) { return Candidate.GetRendererProperties() && Candidate.GetRendererProperties()->GetMergeId() == Focus.RendererMergeId; });
			if (Renderer != nullptr)
			{
				UNiagaraStackEntry* PropertyRow = FindNamedDescendant(*Renderer, Focus.PropertyName);
				return PropertyRow ? PropertyRow : Renderer;
			}
		}

		const bool bTargetsModule = Focus.ModuleNodeGuid.IsValid() || !Focus.ModuleName.IsEmpty();
		UNiagaraStackEntry* SectionEntry = Focus.Section != ENiagaraDiffStackSection::None ? FindSectionEntry(OwnerRoot, Focus) : nullptr;
		if (Focus.Section != ENiagaraDiffStackSection::None && !bTargetsModule)
		{
			UNiagaraStackEntry* PropertyRow = FindNamedDescendant(SectionEntry ? *SectionEntry : OwnerRoot, Focus.PropertyName);
			if (PropertyRow != nullptr || SectionEntry != nullptr)
			{
				return PropertyRow ? PropertyRow : SectionEntry;
			}
		}

		// Name matching is scoped to the section so a same-named module in the particle stack doesn't win.
		UNiagaraStackEntry& ModuleSearchRoot = SectionEntry ? *SectionEntry : OwnerRoot;
		UNiagaraStackItem* Module = nullptr;
		if (Focus.ModuleNodeGuid.IsValid())
		{
			Module = FindDescendant<UNiagaraStackModuleItem>(OwnerRoot, [&Focus](UNiagaraStackModuleItem& Candidate) { return Candidate.GetModuleNode().NodeGuid == Focus.ModuleNodeGuid; });
		}
		if (Module == nullptr)
		{
			Module = FindDescendant<UNiagaraStackItem>(ModuleSearchRoot, [&Focus](UNiagaraStackItem& Candidate) { return HasDisplayName(Candidate, Focus.ModuleName); });
		}
		if (Module == nullptr)
		{
			return SectionEntry;
		}

		if (!Focus.InputName.IsEmpty())
		{
			UNiagaraStackFunctionInput* Input = FindDescendant<UNiagaraStackFunctionInput>(*Module, [&Focus](UNiagaraStackFunctionInput& Candidate) { return Candidate.GetInputParameterHandle().GetName().ToString() == Focus.InputName; });
			if (Input != nullptr)
			{
				return Input;
			}
			UNiagaraStackEntry* NamedRow = FindDescendant<UNiagaraStackEntry>(*Module, [&Focus](UNiagaraStackEntry& Candidate) { return HasDisplayName(Candidate, Focus.InputName); });
			if (NamedRow != nullptr)
			{
				return NamedRow;
			}
		}
		return Module;
	}
}
