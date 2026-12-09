// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Actors/ChaosVDSolverInfoActor.h"
#include "Components/ChaosVDSolverJointConstraintDataComponent.h"
#include "Widgets/SCompoundWidget.h"

class SChaosVDMainTab;
struct FChaosVDSolverDataSelectionHandle;
struct FChaosVDJointConstraintSelectionHandle;
class FChaosVDScene;
class IDetailsView;
class IStructureDetailsView;
class FPropertyPath;
struct FPointerEvent;
class SChaosVDNameListPicker;

struct FChaosVDConstraintDataWrapperBase;

/** Version of FStructOnScope that will take another FStructOnScope, and copy its data over.
 * This allows us update a details panel without making a full rebuild when we want to inspect another struct that is of the same type
 * As long we don't mind the copy and not being able to edit the source struct (which is 99% of the use cases in CVD)
 */
class FReadOnlyCopyStructOnScope : public FStructOnScope
{
public:
	explicit FReadOnlyCopyStructOnScope(const FStructOnScope& StructToCopy);

	void UpdateFromOther(const FStructOnScope& StructToCopy);
};

class SChaosVDConstraintDataInspector : public SCompoundWidget
{
public:
	SChaosVDConstraintDataInspector();

	SLATE_BEGIN_ARGS(SChaosVDConstraintDataInspector)
		{
	}

	SLATE_END_ARGS()

	virtual ~SChaosVDConstraintDataInspector() override;

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, const TWeakPtr<FChaosVDScene>& InScenePtr, const TSharedRef<SChaosVDMainTab>& InMainTab);

	/** Sets a new query data to be inspected */
	virtual void SetConstraintDataToInspect(const TSharedPtr<FChaosVDSolverDataSelectionHandle>& InDataSelectionHandle);

	/** The details views that show the inspected constraint, main data first. Empty when nothing is inspected. */
	TArray<IDetailsView*> GetDetailsViews() const;

	/** Highlights a property row of one of the details views and scrolls it into view, until the next mouse click
	 * anywhere in the editor or ClearPropertyHighlight. */
	void HighlightPropertyUntilClick(IDetailsView& DetailsView, const FPropertyPath& PropertyPath, bool bExpand);

	/** Removes the highlight set by HighlightPropertyUntilClick. */
	void ClearPropertyHighlight();

protected:

	virtual void SetupWidgets();

	virtual TSharedRef<SWidget> GenerateDetailsViewWidget(FMargin Margin);
	virtual TSharedRef<SWidget> GenerateHeaderWidget(FMargin Margin);

	virtual FText GetParticleName(EChaosVDParticlePairIndex ParticleSlot) const;

	/** Label of a particle selector button, with the particle name when the constraint has one. */
	FText GetParticleButtonText(EChaosVDParticlePairIndex ParticleSlot) const;

	void HandleMouseButtonDown(const FPointerEvent& MouseEvent);
	virtual FText GetParticleName(const EChaosVDParticlePairIndex ParticleSlot, const TSharedPtr<FChaosVDSolverDataSelectionHandle>& InSelectionHandle) const;

	TSharedPtr<IStructureDetailsView> CreateDataDetailsView() const;

	TSharedRef<SWidget> GenerateParticleSelectorButtons();
	
	virtual FReply SelectParticleForCurrentSelectedData(EChaosVDParticlePairIndex ParticleSlot);

	bool HasCompatibleStructScopeView(const TSharedRef<FChaosVDSolverDataSelectionHandle>& InSelectionHandle) const;

	EVisibility GetOutOfDateWarningVisibility() const;
	virtual EVisibility GetDetailsSectionVisibility() const;
	EVisibility GetNothingSelectedMessageVisibility() const;

	void RegisterSceneEvents();
	void UnregisterSceneEvents() const;

	virtual void HandleSceneUpdated();

	virtual void ClearInspector();

	FText GetParticleName_Internal(int32 SolverID, int32 ParticleID) const;

	void SelectParticle(int32 SolverID, int32 ParticleID) const;

	FChaosVDConstraintDataWrapperBase* GetConstraintDataFromSelectionHandle() const;
	
	virtual const TSharedRef<FChaosVDSolverDataSelectionHandle>& GetCurrentDataBeingInspected() const;

	TSharedPtr<IStructureDetailsView> MainDataDetailsView;
	TSharedPtr<IStructureDetailsView> ConstraintSecondaryDataDetailsView;
	
	TWeakPtr<FChaosVDScene> SceneWeakPtr;

	mutable TSharedRef<FChaosVDSolverDataSelectionHandle> CurrentDataSelectionHandle;

	TSharedPtr<FReadOnlyCopyStructOnScope> DataBeingInspectedCopy;

	bool bIsUpToDate = true;

	FDelegateHandle HighlightDismissHandle;

	TWeakPtr<SChaosVDMainTab> MainTabWeakPtr;
};
