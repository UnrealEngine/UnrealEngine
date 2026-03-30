// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/SequencerTrackFilterBase.h"

class USequencerTrackFilterSelectedExtension;

class FSequencerTrackFilter_Selected : public FSequencerTrackFilter
{
public:
	static FString StaticName() { return TEXT("Selected"); }

	FSequencerTrackFilter_Selected(ISequencerTrackFilters& InFilterInterface, TSharedPtr<FFilterCategory> InCategory = nullptr);
	virtual ~FSequencerTrackFilter_Selected() override;

	//~ Begin FSequencerTrackFilter
	virtual bool ShouldUpdateOnTrackValueChanged() const override;
	virtual FText GetDefaultToolTipText() const override;
	virtual TSharedPtr<FUICommandInfo> GetToggleCommand() const override;
	virtual void ActiveStateChanged(const bool bInActive) override;
	//~ End FSequencerTrackFilter

	//~ Begin FFilterBase
	virtual FText GetDisplayName() const override;
	virtual FSlateIcon GetIcon() const override;
	//~ End FFilterBase

	//~ Begin IFilter
	virtual FString GetName() const override;
	virtual bool PassesFilter(FSequencerTrackFilterType InItem) const override;
	//~ End IFilter

	void ToggleShowOnlySelectedTracks();

protected:
	void BindSelectionChanged();
	void UnbindSelectionChanged();

	void OnSelectionChanged(UObject* const InObject);

	FDelegateHandle OnSelectionChangedHandle;
	
private:
	
	/** Objects extending this filter. Cached at construction to speed up filtering. */
	const TArray<TWeakObjectPtr<USequencerTrackFilterSelectedExtension>> CachedWeakExtensions;
};
