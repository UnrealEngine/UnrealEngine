// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/FilterBase.h"
#include "Filters/ISequencerFilterBar.h"
#include "Templates/SharedPointer.h"
#include "MovieSceneSequence.h"

struct FSlateBrush;

/** Sequencer base filter for all Sequencer filters (Sequencer, Navigation Tool, etc.) */
template<typename InFilterType>
class FSequencerFilterBase
	: public FFilterBase<InFilterType>
	, public TSharedFromThis<FSequencerFilterBase<InFilterType>>
{
public:
	SEQUENCER_API static bool SupportsLevelSequence(UMovieSceneSequence* const InSequence)
	{
		static UClass* const LevelSequenceClass = FindObject<UClass>(nullptr, TEXT("/Script/LevelSequence.LevelSequence"), true);
		return IsValid(InSequence)
			&& IsValid(LevelSequenceClass)
			&& InSequence->GetClass()->IsChildOf(LevelSequenceClass);
	}

	SEQUENCER_API static bool SupportsUMGSequence(UMovieSceneSequence* const InSequence)
	{
		static UClass* const WidgetAnimationClass = FindObject<UClass>(nullptr, TEXT("/Script/UMG.WidgetAnimation"), true);
		return IsValid(InSequence)
			&& IsValid(WidgetAnimationClass)
			&& InSequence->GetClass()->IsChildOf(WidgetAnimationClass);
	}

	SEQUENCER_API static bool SupportsDaySequence(UMovieSceneSequence* const InSequence)
	{
		static UClass* const DaySequenceClass = FindObject<UClass>(nullptr, TEXT("/Script/DaySequence.DaySequence"), true);
		return IsValid(InSequence)
			&& IsValid(DaySequenceClass)
			&& InSequence->GetClass()->IsChildOf(DaySequenceClass);
	}

	SEQUENCER_API static FText BuildTooltipTextForCommand(const FText& InBaseText, const TSharedPtr<FUICommandInfo>& InCommand)
	{
		const TSharedRef<const FInputChord> FirstValidChord = InCommand->GetFirstValidChord();
		if (FirstValidChord->IsValidChord())
		{
			return FText::Format(NSLOCTEXT("Sequencer", "TrackFilterTooltipText", "{0} ({1})")
				, InBaseText, FirstValidChord->GetInputText());
		}
		return InBaseText;
	}

	FSequencerFilterBase(ISequencerFilterBar& InOutFilterInterface, TSharedPtr<FFilterCategory>&& InCategory = nullptr)
		: FFilterBase<InFilterType>(InCategory)
		, FilterInterface(InOutFilterInterface)
	{}

	//~ Begin IFilter
	SEQUENCER_API virtual bool PassesFilter(InFilterType InItem) const override { return true; };
	//~ End IFilter

	//~ Begin FFilterBase

	SEQUENCER_API virtual FText GetDisplayName() const override { return FText::GetEmpty(); }

	SEQUENCER_API virtual FText GetToolTipText() const override
	{
		if (const TSharedPtr<FUICommandInfo> ToggleCommand = GetToggleCommand())
		{
			return BuildTooltipTextForCommand(GetDefaultToolTipText(), ToggleCommand);
		}
		return GetDefaultToolTipText();
	}

	SEQUENCER_API virtual FLinearColor GetColor() const override { return FLinearColor::White; }

	virtual void ModifyContextMenu(FMenuBuilder& MenuBuilder) override {}

	virtual void SaveSettings(const FString& InIniFilename, const FString& InIniSection, const FString& InSettingsString) const override {}
	virtual void LoadSettings(const FString& InIniFilename, const FString& InIniSection, const FString& InSettingsString) override {}

	virtual bool IsInverseFilter() const override { return false; }

	virtual void ActiveStateChanged(const bool bInActive) override {}

	//~ End FFilterBase

	SEQUENCER_API ISequencer& GetSequencer() const { return FilterInterface.GetSequencer(); }

	SEQUENCER_API virtual ISequencerFilterBar& GetFilterInterface() const { return FilterInterface; }

	SEQUENCER_API virtual FText GetDefaultToolTipText() const { return FText(); }
	SEQUENCER_API virtual FSlateIcon GetIcon() const { return FSlateIcon(); }
	SEQUENCER_API virtual bool IsCustomTextFilter() const { return false; }

	virtual void BindCommands()
	{
		if (const TSharedPtr<FUICommandInfo> ToggleCommand = GetToggleCommand())
		{
			MapToggleAction(ToggleCommand);
		}
	}

	SEQUENCER_API virtual TSharedPtr<FUICommandInfo> GetToggleCommand() const { return nullptr; }

	SEQUENCER_API bool CanToggleFilter() const
	{
		const FString FilterName = GetDisplayName().ToString();
		return FilterInterface.IsFilterActiveByDisplayName(FilterName);
	}

	SEQUENCER_API void ToggleFilter()
	{
		const FString FilterName = GetDisplayName().ToString();
		const bool bNewState = !FilterInterface.IsFilterActiveByDisplayName(FilterName);
		FilterInterface.SetFilterActiveByDisplayName(FilterName, bNewState);
	}

	SEQUENCER_API virtual bool SupportsSequence(UMovieSceneSequence* const InSequence) const { return true; }

protected:
	void MapToggleAction(const TSharedPtr<FUICommandInfo>& InCommand)
	{
		FilterInterface.GetCommandList()->MapAction(
			InCommand,
			FExecuteAction::CreateSP(this, &FSequencerFilterBase::ToggleFilter),
			FCanExecuteAction(),
			FIsActionChecked::CreateSP(this, &FSequencerFilterBase::CanToggleFilter));
	}

	ISequencerFilterBar& FilterInterface;

private:
	//~ Begin IFilter
	/** Hide behind private to force use of GetIcon() instead */
	virtual FName GetIconName() const override { return FName(); }
	//~ End IFilter
};
