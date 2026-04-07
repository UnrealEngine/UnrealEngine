// Copyright Epic Games, Inc. All Rights Reserved.

#include "Filters/Filters/SequencerTrackFilter_Selected.h"

#include "Filters/SequencerFilterBar.h"
#include "Filters/SequencerTrackFilterCommands.h"
#include "Filters/SequencerTrackFilterSelectedExtension.h"
#include "HAL/IConsoleManager.h"
#include "ISequencer.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "Selection.h"
#include "Filters/Utils/HierarchyFilterCache.h"
#include "UObject/UObjectIterator.h"

using namespace UE::Sequencer;

#define LOCTEXT_NAMESPACE "SequencerTrackFilter_Selected"

namespace UE::Sequencer::SelectionDetail
{
static TArray<TWeakObjectPtr<USequencerTrackFilterSelectedExtension>> GetSelectionExtensions()
{
	TArray<TWeakObjectPtr<USequencerTrackFilterSelectedExtension>> Extensions;
	for (TObjectIterator<USequencerTrackFilterSelectedExtension> ExtensionIt(RF_NoFlags); ExtensionIt; ++ExtensionIt)
	{
		USequencerTrackFilterSelectedExtension* PotentialExtension = *ExtensionIt;
		if (PotentialExtension
			&& PotentialExtension->HasAnyFlags(RF_ClassDefaultObject)
			&& !PotentialExtension->GetClass()->HasAnyClassFlags(CLASS_Deprecated | CLASS_Abstract))
		{
			Extensions.Emplace(PotentialExtension);
		}
	}
	return Extensions;
}

/** @return Whether InItem is a child of InSelectedNode. */
static bool IsPartOfHierarchy(const FViewModelPtr& InItem, const FViewModelPtr& InSelectedNode)
{
	if (!InSelectedNode.IsValid())
	{
		return false;
	}
	for (FParentFirstChildIterator It(InSelectedNode, /*bIncludeThis=*/true); It; ++It)
	{
		if (*It == InItem)
		{
			return true;
		}
	}
	
	return false;
}
/** @return Whether InItem is a child of the FViewModels enumerated by USequencerTrackFilterSelectedExtension. */
static bool IsPartOfExtendedSelection(
	const FViewModelPtr& InItem, 
	const FSequencerTrackFilter_Selected& InFilter, 
	TConstArrayView<TWeakObjectPtr<USequencerTrackFilterSelectedExtension>> InWeakExtensions
	)
{
	using EBreakBehavior = USequencerTrackFilterSelectedExtension::EBreakBehavior;
	const auto ProcessExtension = [&InItem, &InFilter](const TWeakObjectPtr<USequencerTrackFilterSelectedExtension>& WeakExtension)
		{
			if (!WeakExtension.IsValid())
			{
				return false;
			}
		
			bool bIsPartOfSelection = false;
			WeakExtension->EnumerateViewModelsConsideredAsSelected(InFilter, [&InItem, &bIsPartOfSelection](const FViewModelPtr& ConsiderSelected)
			{
				bIsPartOfSelection = IsPartOfHierarchy(InItem, ConsiderSelected);
				return bIsPartOfSelection ? EBreakBehavior::Break : EBreakBehavior::Continue;
			});
			return bIsPartOfSelection;
		};
	
	return Algo::AnyOf(InWeakExtensions, ProcessExtension);
}
}

FSequencerTrackFilter_Selected::FSequencerTrackFilter_Selected(ISequencerTrackFilters& InFilterInterface, TSharedPtr<FFilterCategory> InCategory)
	: FSequencerTrackFilter_HierarchyBased(InFilterInterface, MoveTemp(InCategory))
	, CachedWeakExtensions(SelectionDetail::GetSelectionExtensions())
{}

FSequencerTrackFilter_Selected::~FSequencerTrackFilter_Selected()
{
	UnbindEvents();
}

void FSequencerTrackFilter_Selected::BindSelectionChanged()
{
	if (!OnSelectionChangedHandle.IsValid())
	{
		OnSelectionChangedHandle = USelection::SelectionChangedEvent.AddRaw(this, &FSequencerTrackFilter_Selected::OnViewportSelectionChanged);
	}
}

void FSequencerTrackFilter_Selected::UnbindSelectionChanged()
{
	if (OnSelectionChangedHandle.IsValid())
	{
		USelection::SelectionChangedEvent.Remove(OnSelectionChangedHandle);
		OnSelectionChangedHandle.Reset();
	}
}

bool FSequencerTrackFilter_Selected::ShouldUpdateOnTrackValueChanged() const
{
	return true;
}

FText FSequencerTrackFilter_Selected::GetDefaultToolTipText() const
{
	return LOCTEXT("SequencerTrackFilter_SelectedToolTip", "Show only track selected in the viewport");
}

TSharedPtr<FUICommandInfo> FSequencerTrackFilter_Selected::GetToggleCommand() const
{
	return FSequencerTrackFilterCommands::Get().ToggleFilter_Selected;
}

void FSequencerTrackFilter_Selected::ActiveStateChanged(const bool bInActive)
{
	FSequencerTrackFilter::ActiveStateChanged(bInActive);

	if (bInActive)
	{
		BindEvents();
	}
	else
	{
		UnbindEvents();
	}
}

FText FSequencerTrackFilter_Selected::GetDisplayName() const
{
	return LOCTEXT("SequencerTrackFilter_Selected", "Selected");
}

FSlateIcon FSequencerTrackFilter_Selected::GetIcon() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.SelectInViewport"));
}

void FSequencerTrackFilter_Selected::OnPreFilter()
{
	if (!bNeedsPrefilterRebuild)
	{
		return;
	}
	
	TRACE_CPUPROFILER_EVENT_SCOPE(FSequencerTrackFilter_Selected::OnPreFilter);
	bNeedsPrefilterRebuild = false;
	FilterCache.Empty(FilterCache.Num());
	ON_SCOPE_EXIT{ FilterCache.Shrink(); };
	
	const TSharedPtr<FSequencerEditorViewModel> RootViewModel = GetSequencer().GetViewModel();
	const TSharedPtr<FSequencerSelection> SequencerSelection = RootViewModel ? RootViewModel->GetSelection() : nullptr;
	if (!SequencerSelection.IsValid())
	{
		return;
	}
	
	const auto ProcessSelected = [this](const FViewModelPtr& ViewModel)
	{
		if (!FilterCache.Contains(ViewModel))
		{
			IncludeTree(FilterCache, ViewModel);
		}
	};

	for (const FViewModelPtr& ViewModel : SequencerSelection->Outliner)
	{
		ProcessSelected(ViewModel);
	}
	
	for (const TWeakObjectPtr<USequencerTrackFilterSelectedExtension>& Extension : CachedWeakExtensions)
	{
		if (!Extension.IsValid())
		{
			continue;
		}
		
		Extension->EnumerateViewModelsConsideredAsSelected(*this, [&ProcessSelected](const FViewModelPtr& ViewModel)
		{
			ProcessSelected(ViewModel);
			return USequencerTrackFilterSelectedExtension::EBreakBehavior::Continue;
		});
	}
}

FString FSequencerTrackFilter_Selected::GetName() const
{
	return StaticName();
}

FFilterResult FSequencerTrackFilter_Selected::Evaluate(FSequencerTrackFilterType InItem) const
{
	// TODO UE-371829: Remove this CVar
	const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("Sequencer.UseNewFilteringAlgorithm"));
	const bool bUseOldAlgorithm = !ensure(Variable) || !Variable->GetBool();
	if (bUseOldAlgorithm)
	{
		const TSharedPtr<FSequencerEditorViewModel> ViewModel = GetSequencer().GetViewModel();
		if (!ViewModel.IsValid())
		{
			return EItemFilterState::Exclude;
		}
 
		const TSharedPtr<FSequencerSelection> SequencerSelection = ViewModel->GetSelection();
		if (!SequencerSelection.IsValid())
		{
			return EItemFilterState::Exclude;
		}
		const bool bIsPartOfSequencerSelection = Algo::AnyOf(SequencerSelection->Outliner, [InItem](const FViewModelPtr& Selected)
		{
			return SelectionDetail::IsPartOfHierarchy(InItem, Selected);
		});
		
		const bool bPasses = bIsPartOfSequencerSelection 
			// Allow external logic to make us pretend like additional items are selected without actually modifying FSequencerSelection::Outliner.
			|| SelectionDetail::IsPartOfExtendedSelection(InItem, *this, CachedWeakExtensions);
		return bPasses ? EItemFilterState::Include : EItemFilterState::Exclude;
	}
	
	return EvaluateFilterCache(FilterCache, InItem);
}

void FSequencerTrackFilter_Selected::BindEvents()
{
	BindSelectionChanged();
	
	const TSharedPtr<FSequencerEditorViewModel> RootViewModel = GetSequencer().GetViewModel();
	const TSharedPtr<FSequencerSelection> SequencerSelection = RootViewModel ? RootViewModel->GetSelection() : nullptr;
	if (SequencerSelection)
	{
		SequencerSelection->OnChanged.AddRaw(this, &FSequencerTrackFilter_Selected::OnSequencerSelectionChanged);
	}
}

void FSequencerTrackFilter_Selected::UnbindEvents()
{
	UnbindSelectionChanged();
	
	const TSharedPtr<FSequencerEditorViewModel> RootViewModel = GetSequencer().GetViewModel();
	const TSharedPtr<FSequencerSelection> SequencerSelection = RootViewModel ? RootViewModel->GetSelection() : nullptr;
	if (SequencerSelection)
	{
		SequencerSelection->OnChanged.RemoveAll(this);
	}
}

void FSequencerTrackFilter_Selected::OnSequencerSelectionChanged()
{
	bNeedsPrefilterRebuild = true;
	FilterInterface.RequestFilterUpdate();
}

void FSequencerTrackFilter_Selected::OnViewportSelectionChanged(UObject* const InObject)
{
	bNeedsPrefilterRebuild = true;
	FilterInterface.RequestFilterUpdate();
}

#undef LOCTEXT_NAMESPACE
