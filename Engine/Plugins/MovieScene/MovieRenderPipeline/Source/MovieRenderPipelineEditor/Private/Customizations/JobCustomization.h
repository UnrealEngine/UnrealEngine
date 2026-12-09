// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorUndoClient.h"
#include "IDetailCustomization.h"
#include "UObject/WeakObjectPtr.h"

class FObjectPostSaveContext;
class IDetailCategoryBuilder;
class IDetailLayoutBuilder;
class UMovieGraphConfig;
class UMoviePipelineExecutorJob;
class UMoviePipelineExecutorShot;
class UPackage;
enum class EMoviePipelineConfigMode : uint8;

/**
 * Detail customization for jobs and shots in the queue panel.
 *
 * Surfaces the Basic configuration mode UI (segmented control, output/rendering categories,
 * shot override toggles) in addition to the existing Graph/Preset variable assignments.
 * When several jobs (or several shots) are selected, the settings they have in common are
 * edited for all of them at once.
 */
class FJobDetailsCustomization : public IDetailCustomization, public FEditorUndoClient
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();
	virtual ~FJobDetailsCustomization() override = default;

	virtual void PendingDelete() override;

protected:
	//~ Begin IDetailCustomization interface
	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& InDetailBuilder) override;
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	//~ End IDetailCustomization interface

	//~ Begin FEditorUndoClient interface
	virtual bool MatchesContext(const FTransactionContext& InContext, const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const override;
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;
	//~ End FEditorUndoClient interface

private:
	void RequestLayoutRefresh() const;
	void RefreshLayout(const FString&, UPackage*, FObjectPostSaveContext) const;
	void RefreshLayout(UMoviePipelineExecutorShot*, UMovieGraphConfig*) const;
	void RefreshLayout(UMoviePipelineExecutorJob*, UMovieGraphConfig*) const;
	void RefreshLayout(UMoviePipelineExecutorJob*, EMoviePipelineConfigMode) const;

	/** Adds the Configuration mode row (segmented control + mode-dependent sub-widget) for primary jobs. */
	void AddConfigurationModeRow(IDetailCategoryBuilder& InCategory);

	/**
	 * Runs InFunction on every selected job inside a single transaction. The layout is refreshed once afterwards rather than once per job
	 * that reports a change.
	 */
	void ModifySelectedJobs(const FText& InTransactionText, TFunctionRef<void(UMoviePipelineExecutorJob&)> InFunction);

	/** Returns true if InObject is one of the customized jobs or shots, or is contained in one of them. */
	bool IsCustomizedObjectOrSubobject(const UObject* InObject) const;

	/** The details builder associated with the customization. Only valid while the details are being customized. */
	IDetailLayoutBuilder* DetailBuilder = nullptr;

	/**
	 * The details builder associated with the customization, used to refresh the layout later on. The customization can outlive its builder
	 * (eg, while it waits to be deleted after a refresh), so it is held weakly.
	 */
	TWeakPtr<IDetailLayoutBuilder> WeakDetailBuilder;

	/** The primary jobs that are selected in the UI (empty if shots are selected). */
	TArray<TWeakObjectPtr<UMoviePipelineExecutorJob>> SelectedJobs;

	/** The shots that are selected in the UI (empty if jobs are selected). */
	TArray<TWeakObjectPtr<UMoviePipelineExecutorShot>> SelectedShots;

	/** The primary jobs that own the selected shots (empty if jobs are selected). */
	TArray<TWeakObjectPtr<UMoviePipelineExecutorJob>> SelectedShotOwnerJobs;

	/** If set, layout refresh requests are ignored (because a refresh is already going to happen). */
	bool bIsRefreshSuppressed = false;
};
