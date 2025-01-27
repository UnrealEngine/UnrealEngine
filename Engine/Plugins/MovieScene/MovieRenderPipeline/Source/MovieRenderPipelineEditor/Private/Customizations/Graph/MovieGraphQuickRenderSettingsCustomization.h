// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Graph/MovieGraphQuickRenderSettings.h"
#include "IDetailCustomization.h"
#include "IDetailGroup.h"
#include "MovieGraphCustomizationUtils.h"
#include "MoviePipelineQueue.h"
#include "MoviePipelineUtils.h"
#include "PropertyHandle.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "MoviePipelineQuickRenderSettings"

/** Customize how properties for QuickRenderSettings appear in the details panel. */
class FMovieGraphQuickRenderSettingsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShared<FMovieGraphQuickRenderSettingsCustomization>();
	}

	virtual ~FMovieGraphQuickRenderSettingsCustomization() override
	{
	}

	virtual void PendingDelete() override
	{
		// Unregister delegates. It's important to do this in PendingDelete() vs the destructor because the destructor is not called before the next
		// details panel is created (via ForceRefreshDetails()), leading to an exponential increase in the number of delegates registered.
		
		UPackage::PackageSavedWithContextEvent.RemoveAll(this);

		if (QuickRenderSettings.IsValid())
		{
			QuickRenderSettings->OnGraphChangedDelegate.RemoveAll(this);
		}
	}

protected:
	//~ Begin IDetailCustomization interface
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& InDetailBuilder) override
	{
		DetailBuilder = InDetailBuilder.Get();
		CustomizeDetails(*InDetailBuilder);
	}

	void RefreshLayout(const FString&, UPackage*, FObjectPostSaveContext) const
	{
		DetailBuilder->ForceRefreshDetails();

		// Refresh the variable assignments (since the variables within the graph may have changed, thus the variable assignments need to be updated)
		MoviePipeline::RefreshVariableAssignments(QuickRenderSettings->GraphPreset.LoadSynchronous(), QuickRenderSettings->GraphVariableAssignments, QuickRenderSettings.Get());
	}

	void RefreshLayout() const
	{
		// Note: The settings object will take care of refreshing variable assignments on itself in the case where the graph preset asset is updated to be a different asset
		DetailBuilder->ForceRefreshDetails();
	}

	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override
	{
		// Refresh the customization every time a save happens. Use this opportunity to update the variables in the UI. We could update the UI before
		// a save occurs, but this would be very difficult to get right when multiple subgraphs are involved.
		UPackage::PackageSavedWithContextEvent.AddSP(this, &FMovieGraphQuickRenderSettingsCustomization::RefreshLayout);
		
		TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
		InDetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);

		if (ObjectsBeingCustomized.IsEmpty() || (ObjectsBeingCustomized.Num() > 1))
		{
			return;
		}

		QuickRenderSettings = Cast<UMovieGraphQuickRenderSettings>(ObjectsBeingCustomized[0]);
		if (!QuickRenderSettings.IsValid())
		{
			return;
		}

		// Hide the original assignments property (since it presents an asset picker).
		const TSharedRef<IPropertyHandle> GraphVariableAssignmentsProperty =
			InDetailBuilder.GetProperty(TEXT("GraphVariableAssignments"), UMovieGraphQuickRenderSettings::StaticClass());
		InDetailBuilder.HideProperty(GraphVariableAssignmentsProperty);

		// Refresh the UI if the graph preset changes (so the new variable assignments are displayed).
		QuickRenderSettings->OnGraphChangedDelegate.AddSP(this, &FMovieGraphQuickRenderSettingsCustomization::RefreshLayout);

		// Set up the category for variable assignments.
		IDetailCategoryBuilder& PrimaryGraphVariablesCategory = InDetailBuilder.EditCategory(
			"PrimaryGraphVariables", LOCTEXT("PrimaryGraphVariablesCategory", "Primary Graph Variables"));

		// Get the other categories for sort-order purposes.
		IDetailCategoryBuilder& ConfigurationCategory = InDetailBuilder.EditCategory("Configuration");
		IDetailCategoryBuilder& QuickRenderCategory = InDetailBuilder.EditCategory("Quick Render");

		// Set the variable assignments category as hidden by default, and add the variable assignments. Individual categories will be made visible if variables are added under them.
		PrimaryGraphVariablesCategory.SetCategoryVisibility(false);
		UE::MovieRenderPipelineEditor::Private::AddVariableAssignments(QuickRenderSettings->GraphVariableAssignments, PrimaryGraphVariablesCategory, DetailBuilder);

		// Give the categories a specific ordering.
		int32 SortOrder = 0;
		ConfigurationCategory.SetSortOrder(SortOrder);
		QuickRenderCategory.SetSortOrder(++SortOrder);
		PrimaryGraphVariablesCategory.SetSortOrder(++SortOrder);
	}
	//~ End IDetailCustomization interface

private:
	/** The details builder associated with the customization. */
	IDetailLayoutBuilder* DetailBuilder = nullptr;

	/** The quick render settings being displayed. */
	TWeakObjectPtr<UMovieGraphQuickRenderSettings> QuickRenderSettings = nullptr;
};

#undef LOCTEXT_NAMESPACE