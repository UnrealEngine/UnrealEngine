// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosVDBaseSceneObject.h"
#include "Chaos/Core.h"
#include "ChaosVDCharacterGroundConstraintDataProviderInterface.h"
#include "ChaosVDGeometryDataComponent.h"
#include "ChaosVDSceneParticleFlags.h"
#include "DataWrappers/ChaosVDParticleDataWrapper.h"
#include "DataWrappers/ChaosVDCollisionDataWrappers.h"

#include "ChaosVDSceneParticle.generated.h"

class IEditorDataStorageCompatibilityProvider;
class IEditorDataStorageProvider;

USTRUCT()
struct FChaosVDSceneParticle : public FChaosVDBaseSceneObject
{
	
GENERATED_BODY()

public:
	virtual ~FChaosVDSceneParticle() override;

	FChaosVDSceneParticle();

	void PreUpdateFromRecordedParticleData(const TSharedPtr<FChaosVDParticleDataWrapper>& InRecordedData, const Chaos::FRigidTransform3& SimulationTransform);
	void ProcessPendingParticleDataUpdates();

	void UpdateGeometry(const Chaos::FConstImplicitObjectPtr& InImplicitObject, EChaosVDActorGeometryUpdateFlags OptionsFlags = EChaosVDActorGeometryUpdateFlags::None);

	void UpdateGeometry(uint32 NewGeometryHash, EChaosVDActorGeometryUpdateFlags OptionsFlags = EChaosVDActorGeometryUpdateFlags::None);

	TSharedPtr<const FChaosVDParticleDataWrapper> GetParticleData()
	{
		return ParticleDataPtr;
	}

	virtual void SetParent(const TSharedPtr<FChaosVDBaseSceneObject>& NewParent) override;

	void UpdateGeometryComponentsVisibility();
	void UpdateGeometryColors();

	/** Changes the active state of this CVD Particle Actor */
	void SetIsActive(bool bNewActive);

	void AddHiddenFlag(EChaosVDHideParticleFlags Flag);

	void RemoveHiddenFlag(EChaosVDHideParticleFlags Flag);

	EChaosVDHideParticleFlags GetHideFlags() const
	{
		return HideParticleFlags;
	}

	bool IsVisible() const
	{
		return HideParticleFlags == EChaosVDHideParticleFlags::None;
	}

	/** Returns true if this particle actor is active - Inactive Particle actors are still in the world but with outdated data
	 * and hidden from the viewport and outliner. They represent particles that were destroyed.
	 */
	bool IsActive() const
	{
		return bIsActive;
	}

	FBox GetComponentsBoundingBox() const;

	// BEGIN IChaosVDCollisionDataProvider Interface
	TConstArrayView<TSharedPtr<FChaosVDParticlePairMidPhase>> GetCollisionData();
	bool HasCollisionData();
	FName GetProviderName();
	// END IChaosVDCollisionDataProvider Interface

	// BEGIN IChaosVDCharacterGroundConstraintDataProviderInterface
	void GetCharacterGroundConstraintData(TArray<TSharedPtr<FChaosVDCharacterGroundConstraint>>& OutConstraintsFound);
	bool HasCharacterGroundConstraintData();
	// END IChaosVDCharacterGroundConstraintDataProviderInterface

	void SetIsServerParticle(bool bNewIsServer)
	{
		bIsServer = bNewIsServer;
	}

	bool GetIsServerParticle() const
	{
		return bIsServer;
	}

	void UpdateMeshInstancesSelectionState();

	// BEGIN IChaosVDGeometryOwner Interface
	TConstArrayView<TSharedRef<FChaosVDMeshDataInstanceHandle>> GetMeshInstances() const
	{
		return MeshDataHandles;
	}

	virtual void SetSelectedMeshInstance(const TWeakPtr<FChaosVDMeshDataInstanceHandle>& GeometryInstanceToSelect);

	virtual TWeakPtr<FChaosVDMeshDataInstanceHandle> GetSelectedMeshInstance() const
	{
		return CurrentSelectedGeometryInstance;
	}

	void HandleNewGeometryLoaded(uint32 GeometryID, const Chaos::FConstImplicitObjectPtr& InGeometryData);
	// END IChaosVDGeometryOwner Interface

	void HandleDeSelected();
	void HandleSelected();

	bool IsSelected();

	void SetScene(const TWeakPtr<FChaosVDScene>& NewScene)
	{
		SceneWeakPtr = NewScene;
	}
	
	TWeakPtr<FChaosVDScene> GetScene() const
	{
		return SceneWeakPtr;
	}

	TWeakPtr<FChaosVDSceneParticle> GetParentParticle()
	{
		return ParentParticleInstance;
	}

	EChaosVDSceneParticleDirtyFlags GetDirtyFlags() const
	{
		return DirtyFlags;
	}

	void UpdateTEDSData();

protected:

	void SyncTEDSRegistration(IEditorDataStorageProvider* StorageProvider, IEditorDataStorageCompatibilityProvider* DataStorageCompatibility);
	void SyncTEDSTags();

	void UpdateParent(const TSharedPtr<FChaosVDParticleDataWrapper>& InRecordedData);

	void ProcessUpdatedAndRemovedHandles(TArray<TSharedPtr<FChaosVDExtractedGeometryDataHandle>>& OutExtractedGeometryDataHandles);

	const TArray<TSharedPtr<FChaosVDParticlePairMidPhase>>* GetCollisionMidPhasesArray() const;

	const TArray<TSharedPtr<FChaosVDConstraintDataWrapperBase>>* GetCharacterGroundConstraintArray() const;

	void UpdateShapeDataComponents();

	void ApplyPendingTransformData();

	template<typename TTaskCallback>
	void VisitGeometryInstances(const TTaskCallback& VisitorCallback);

	uint8 bIsGeometryDataGenerationStarted : 1 = false;
	uint8 bIsActive: 1 = false;
	uint8 bIsServer: 1 = false;
	EChaosVDHideParticleFlags HideParticleFlags = EChaosVDHideParticleFlags::None;
	EChaosVDSceneParticleDirtyFlags DirtyFlags = EChaosVDSceneParticleDirtyFlags::None;

	TWeakPtr<FChaosVDSceneParticle> ParentParticleInstance;

	TSharedPtr<FChaosVDParticleDataWrapper> ParticleDataPtr;

	FDelegateHandle GeometryUpdatedDelegate;

	TArray<TSharedRef<FChaosVDMeshDataInstanceHandle>> MeshDataHandles;

	TWeakPtr<FChaosVDMeshDataInstanceHandle> CurrentSelectedGeometryInstance;

	TWeakPtr<FChaosVDScene> SceneWeakPtr;

	FTransform PendingParticleTransform;
	FTransform CachedSimulationTransform;

	friend class FChaosVDSceneParticleCustomization;
	friend class UChaosVDParticleDataComponent;
};

template <typename TVisitorCallback>
void FChaosVDSceneParticle::VisitGeometryInstances(const TVisitorCallback& VisitorCallback)
{
	for (TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle : MeshDataHandles)
	{
		VisitorCallback(MeshDataHandle);
	}
}
