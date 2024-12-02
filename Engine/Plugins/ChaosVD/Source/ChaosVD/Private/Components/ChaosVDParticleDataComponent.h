// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosVDScene.h"
#include "ChaosVDSceneParticle.h"
#include "Components/ChaosVDSolverDataComponent.h"
#include "TEDS/ChaosVDSelectionInterface.h"
#include "TEDS/ChaosVDStructTypedElementData.h"
#include "ChaosVDParticleDataComponent.generated.h"

struct FChaosVDParticleDataWrapper;
struct FChaosVDSceneParticle;
/**
 * Component that will reference all particle data for a specific solver for the current frame.
 * Currently it is empty and only used to interface with the component visualizer system for particle data,
 * but when we eventually remove the dependency on actors to represent particles as planned, the particle data will be referenced in this component.\
 * (similarly to how the Scene Query Data and Collision Data is referenced in their respective components)
 */
UCLASS()
class UChaosVDParticleDataComponent : public UChaosVDSolverDataComponent
{
public:

	UChaosVDParticleDataComponent();

private:
	GENERATED_BODY()

public:

	virtual void ClearData() override;

	virtual void UpdateFromNewSolverStageData(const FChaosVDSolverFrameData& InSolverFrameData, const FChaosVDFrameStageData& InSolverFrameStageData) override;
	virtual void UpdateFromSolverFrameData(const FChaosVDSolverFrameData& InSolverFrameData) override;
	
	template <class TCallback>
	void VisitSelectedParticleData(TCallback VisitCallback) const;

	template <class TCallback>
	void VisitAllParticleData(TCallback VisitCallback) const;

	virtual void SetVisibility(bool bNewIsVisible) override;

	TSharedPtr<FChaosVDSceneParticle> GetParticleInstanceByID(int32 ParticleID) const;
	TSharedPtr<FChaosVDSceneParticle> GetParticleInstanceByID_AssumesLocked(int32 ParticleID) const;

	TSharedPtr<FChaosVDBaseSceneObject> GetParticleContainerByType(EChaosVDParticleType ParticleType);
	TSharedPtr<FChaosVDBaseSceneObject> GetParticleContainerByType_AssumesLocked(EChaosVDParticleType ParticleType);

	const TSortedMap<EChaosVDParticleType, TSharedPtr<FChaosVDBaseSceneObject>>& GetParticleSceneContainersByType()
	{
		return ParticleSceneContainersByType;
	}

	FChaosVDSceneParticle* GetSelectedParticle() const;

protected:

	int32 GetMaxElementCountForBatchTEDSUpdate_AssumesLocked() const;

	void BatchTEDSSyncFromWorldTagUpdate(TArray<UE::Editor::DataStorage::RowHandle, TInlineAllocator<256, TMemStackAllocator<>>>& ParticlesPendingTEDSTagSync);
	void BatchTEDSSyncFromWorldTagUpdate(TArray<UE::Editor::DataStorage::RowHandle, TInlineAllocator<256, TMemStackAllocator<>>>& ParticlesPendingTEDSTagSync, 	const IEditorDataStorageCompatibilityProvider* CompatibilityStorage, IEditorDataStorageProvider* DataStorage);

	void ProcessRemovedParticles_AssumesLocked(const TSharedRef<FChaosVDScene>& SceneRef, const FChaosVDSolverFrameData& InSolverFrameData, const FChaosVDFrameStageData& InSolverFrameStageData, const TSet<int32>& ParticlesUpdatedIDsForKeyFrameDiff);

	void BatchApplySolverVisibilityToParticle(bool bNewIsVisible);

	void HandleVisibilitySettingsUpdated(UObject* SettingsObject);
	void HandleColorsSettingsUpdated(UObject* SettingsObject);

	bool IsServerData();
	const FString& GetSolverName();

	/** Creates an ChaosVDParticle actor for the Provided recorded Particle Data */
	TSharedRef<FChaosVDSceneParticle> CreateSceneParticle_AssumesLocked(const TSharedRef<FChaosVDParticleDataWrapper>& InParticleData, const FChaosVDSolverFrameData& InFrameData);

	TOptional<bool> bCachedIsServerData;
	TOptional<FString> bCachedSolverName;

	TSortedMap<EChaosVDParticleType, TSharedPtr<FChaosVDBaseSceneObject>> ParticleSceneContainersByType;

	TSortedMap<EChaosVDParticleType, FName> FolderPathByParticlePath;

	TMap<int32, TSharedRef<FChaosVDSceneParticle>> SolverParticlesByID;

	mutable FRWLock ParticleSceneObjectsLock;
};

template <typename TCallback>
void UChaosVDParticleDataComponent::VisitSelectedParticleData(TCallback VisitCallback) const
{
	TSharedPtr<FChaosVDScene> ScenePtr = SceneWeakPtr.Pin();
	if (!ScenePtr)
	{
		return;
	}
	using namespace Chaos::VD::TypedElementDataUtil;

	TArray<FTypedElementHandle, TInlineAllocator<8>> SelectedParticlesHandles;
	ScenePtr->GetElementSelectionSet()->GetSelectedElementHandles(SelectedParticlesHandles, UChaosVDSelectionInterface::StaticClass());

	for (const FTypedElementHandle& SelectedParticleHandle : SelectedParticlesHandles)
	{
		if (FChaosVDSceneParticle* ParticleInstance = GetStructDataFromTypedElementHandle<FChaosVDSceneParticle>(SelectedParticleHandle))
		{
			TSharedPtr<const FChaosVDParticleDataWrapper> ParticleDataViewer = ParticleInstance ? ParticleInstance->GetParticleData() : nullptr;
	
			if (!ensure(ParticleDataViewer))
			{
				continue;
			}

			if (ParticleDataViewer->SolverID != SolverID)
			{
				continue;
			}

			if (!VisitCallback(ParticleDataViewer))
			{
				return;
			}
		}
	}
}

template <typename TCallback>
void UChaosVDParticleDataComponent::VisitAllParticleData(TCallback VisitCallback) const
{
	FReadScopeLock ReadLock(ParticleSceneObjectsLock);

	for (const TPair<int32, TSharedRef<FChaosVDSceneParticle>>& ParticleWithIDPair : SolverParticlesByID)
	{
		TSharedPtr<const FChaosVDParticleDataWrapper> ParticleDataViewer = ParticleWithIDPair.Value->GetParticleData();
		if (!ensure(ParticleDataViewer))
		{
			continue;
		}

		if (!VisitCallback(ParticleDataViewer))
		{
			return;
		}
	}
}
