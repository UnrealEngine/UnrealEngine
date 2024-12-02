// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVDSceneParticle.h"

#include "ChaosVDGeometryBuilder.h"
#include "ChaosVDModule.h"
#include "ChaosVDScene.h"
#include "Actors/ChaosVDSolverInfoActor.h"
#include "Components/ChaosVDInstancedStaticMeshComponent.h"
#include "Components/ChaosVDParticleDataComponent.h"
#include "Components/ChaosVDSolverCharacterGroundConstraintDataComponent.h"
#include "Components/ChaosVDSolverCollisionDataComponent.h"
#include "Components/ChaosVDStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DataWrappers/ChaosVDParticleDataWrapper.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Engine/StaticMesh.h"
#include "TEDS/ChaosVDParticleEditorDataFactory.h"
#include "TEDS/ChaosVDStructTypedElementData.h"
#include "TEDS/ChaosVDTedsUtils.h"
#include "Visualizers/ChaosVDSolverCollisionDataComponentVisualizer.h"

namespace Chaos::VisualDebugger::Cvars
{
	static bool bForceStaticMeshComponentUse = false;
	static FAutoConsoleVariableRef CVarChaosVDForceStaticMeshComponentUse(
		TEXT("p.Chaos.VD.Tool.ForceStaticMeshComponentUse"),
		bForceStaticMeshComponentUse,
		TEXT("If true, static mesh components will be used instead of Instanced Static mesh components when recreating the geometry for each particle"));
}

FChaosVDSceneParticle::~FChaosVDSceneParticle()
{
	VisitGeometryInstances([](const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle)
	{
		if (IChaosVDGeometryComponent* AsGeometryComponent = Cast<IChaosVDGeometryComponent>(MeshDataHandle->GetMeshComponent()))
		{
			AsGeometryComponent->RemoveMeshInstance(MeshDataHandle);
		}
	});

	MeshDataHandles.Empty();

	SetIsActive(false);
}

FChaosVDSceneParticle::FChaosVDSceneParticle()
{
	static FString UnnamedParticle("UnnamedParticle");
	SetDisplayName(UnnamedParticle);

	static FName DefaultIconName("RigidBodyIcon");
	SetIconName(DefaultIconName);
}

void FChaosVDSceneParticle::UpdateTEDSData()
{
	using namespace UE::Editor::DataStorage;
	SyncTEDSRegistration(GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName), GetMutableDataStorageFeature<IEditorDataStorageCompatibilityProvider>(CompatibilityFeatureName));
	SyncTEDSTags();
}

void FChaosVDSceneParticle::SyncTEDSRegistration(IEditorDataStorageProvider* StorageProvider, IEditorDataStorageCompatibilityProvider* DataStorageCompatibility)
{
	using namespace Chaos::VD::TedsUtils;
	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Active))
	{
		if (StorageProvider)
		{
			if (IsActive())
			{
				CachedRowHandle = AddObjectToDataStorage(this, StorageProvider, DataStorageCompatibility);
			}
			else
			{
				RemoveObjectToFromDataStorage(this, DataStorageCompatibility);
			}
		}
		EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Active);
	}
}

void FChaosVDSceneParticle::SyncTEDSTags()
{
	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::TEDS))
	{
		using namespace UE::Editor::DataStorage;

		if (CachedRowHandle != InvalidRowHandle)
		{
			if (IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName))
			{
				DataStorage->AddColumn<FTypedElementSyncFromWorldTag>(CachedRowHandle);
			}	
		}
	}

	EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::TEDS);
}

void FChaosVDSceneParticle::UpdateParent(const TSharedPtr<FChaosVDParticleDataWrapper>& InRecordedData)
{
	TSharedPtr<FChaosVDScene> ScenePtr = SceneWeakPtr.Pin();

	if (ScenePtr && InRecordedData->ParticleCluster.HasValidData())
	{
		if (TSharedPtr<FChaosVDSceneParticle> ParentParticle = ScenePtr->GetParticleInstance(InRecordedData->SolverID, InRecordedData->ParticleCluster.ParentParticleID))
		{
			SetParent(ParentParticle);
		}
		else if (AChaosVDSolverInfoActor* SolverData = ScenePtr->GetSolverInfoActor(InRecordedData->SolverID))
		{
			if (UChaosVDParticleDataComponent* ParticleDataComponent = SolverData->GetParticleDataComponent())
			{
				SetParent(ParticleDataComponent->GetParticleContainerByType(InRecordedData->Type));
			}
			else
			{
				SetParent(nullptr);
			}
		}
		else
		{
			SetParent(nullptr);
		}
	}

	EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::TEDS);

	EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Parent);
}

void FChaosVDSceneParticle::PreUpdateFromRecordedParticleData(const TSharedPtr<FChaosVDParticleDataWrapper>& InRecordedData, const Chaos::FRigidTransform3& SimulationTransform)
{
	if (!ensure(InRecordedData.IsValid()))
	{
		return;	
	}
	
	if (!ParticleDataPtr
		|| ParticleDataPtr->ParticleCluster.HasValidData() != InRecordedData->ParticleCluster.HasValidData()
		|| ParticleDataPtr->ParticleCluster.ParentParticleID != InRecordedData->ParticleCluster.ParentParticleID)
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Parent);
	}

	//TODO: Make the simulation transform be cached on the CVD Scene, so we can query from it when needed
	// Copying it to each particle actor is not efficient
	CachedSimulationTransform = SimulationTransform;

	if (InRecordedData->ParticlePositionRotation.HasValidData())
	{
		const FVector TargetLocation = SimulationTransform.TransformPosition(InRecordedData->ParticlePositionRotation.MX);
		const FVector CurrentLocation = SimulationTransform.TransformPosition(ParticleDataPtr && ParticleDataPtr->ParticlePositionRotation.HasValidData() ? ParticleDataPtr->ParticlePositionRotation.MX : FVector::ZeroVector);

		const FQuat TargetRotation = SimulationTransform.GetRotation() * InRecordedData->ParticlePositionRotation.MR;
		const FQuat CurrentRotation = SimulationTransform.GetRotation() * (ParticleDataPtr && ParticleDataPtr->ParticlePositionRotation.HasValidData() ? ParticleDataPtr->ParticlePositionRotation.MR : FQuat::Identity);

		PendingParticleTransform.SetLocation(TargetLocation);
		PendingParticleTransform.SetRotation(TargetRotation);
		PendingParticleTransform.SetScale3D(FVector(1.0f,1.0f,1.0f));

		if (CurrentRotation != TargetRotation || CurrentLocation != TargetLocation)
		{
			EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Transform);
		}
	}

	// This is iterating and comparing each element of the array,
	// We might need to find a faster way of determine if the data changed, but for now this is faster than assuming it changed
	const bool bShapeDataIsDirty = !ParticleDataPtr || (ParticleDataPtr->CollisionDataPerShape != InRecordedData->CollisionDataPerShape);
	const bool bDisabledStateChanged = ParticleDataPtr && (ParticleDataPtr->ParticleDynamicsMisc.bDisabled != InRecordedData->ParticleDynamicsMisc.bDisabled);
	const bool bHasNewGeometry = !ParticleDataPtr || (ParticleDataPtr->GeometryHash != InRecordedData->GeometryHash);
	const bool bStateChanged = !ParticleDataPtr || (ParticleDataPtr->ParticleDynamicsMisc.MObjectState != InRecordedData->ParticleDynamicsMisc.MObjectState);

	static FString UnnamedParticle("UnnamedParticle");
	if (!ParticleDataPtr)
	{
		SetDisplayName(InRecordedData->DebugName.IsEmpty() ? UnnamedParticle : InRecordedData->DebugName);
	}

	ParticleDataPtr = InRecordedData;

	if (bHasNewGeometry)
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Geometry);
	}

	// Now that we have updated particle data, update the Shape data and visibility as needed
	if (bShapeDataIsDirty || bHasNewGeometry)
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::CollisionData);
	}
	else if (bDisabledStateChanged)
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility);
	}

	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility) || EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Parent))
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::TEDS);
	}

	if (bStateChanged || EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility)
		|| EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::CollisionData)
		|| EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Geometry))
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Coloring);
	}
	
	EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::PreUpdatePass);
}

void FChaosVDSceneParticle::ProcessPendingParticleDataUpdates()
{
	if (!ensure(IsInGameThread()))
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("Attempted to update for particle [%s] outside of the game thread!. This is not supported!"), *GetDisplayName())
		return;
	}

	if (!ensure(EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::PreUpdatePass)))
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("Attempted to process update for particle [%s] without doing a pre pass first!. Current particle data is out of date!"), *GetDisplayName())
		return;
	}

	if (!ParticleDataPtr)
	{
		return;
	}

	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Geometry))
	{
		UpdateGeometry(ParticleDataPtr->GeometryHash, EChaosVDActorGeometryUpdateFlags::ForceUpdate);
	}
	
	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Transform))
	{
		ApplyPendingTransformData();
	}

	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::CollisionData))
	{
		UpdateShapeDataComponents();
	}

	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility))
	{
		UpdateGeometryComponentsVisibility();
	}

	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Coloring))
	{
		UpdateGeometryColors();
	}

	if (EnumHasAnyFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Parent))
	{
		UpdateParent(ParticleDataPtr);
	}

	EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::PreUpdatePass);
}

void FChaosVDSceneParticle::SetSelectedMeshInstance(const TWeakPtr<FChaosVDMeshDataInstanceHandle>& GeometryInstanceToSelect)
{
	if (!ParticleDataPtr)
	{
		return;
	}

	const TSharedPtr<FChaosVDMeshDataInstanceHandle> GeometryInstanceToSelectPtr = GeometryInstanceToSelect.Pin();
	if (!GeometryInstanceToSelectPtr)
	{
		return;
	}

	if (ensure(ParticleDataPtr->ParticleIndex == GeometryInstanceToSelectPtr->GetOwningParticleID()))
	{
		CurrentSelectedGeometryInstance = GeometryInstanceToSelect;
	}
}

void FChaosVDSceneParticle::HandleNewGeometryLoaded(uint32 GeometryID, const Chaos::FConstImplicitObjectPtr& InGeometryData)
{
	UpdateGeometry(InGeometryData, EChaosVDActorGeometryUpdateFlags::ForceUpdate);
}

void FChaosVDSceneParticle::HandleDeSelected()
{
	CurrentSelectedGeometryInstance = nullptr;
	UpdateMeshInstancesSelectionState();
}

void FChaosVDSceneParticle::HandleSelected()
{
	UpdateMeshInstancesSelectionState();
}

bool FChaosVDSceneParticle::IsSelected()
{
	// The implementation of this method in UObject, used a global edit callback,
	// but as we don't use the global editor selection system, we need to re-route it.
	if (const TSharedPtr<FChaosVDScene> ScenePtr = SceneWeakPtr.Pin())
	{
		return ScenePtr->IsSelected(Chaos::VD::TypedElementDataUtil::AcquireTypedElementHandleForStruct(this, true));
	}

	return false;
}

void FChaosVDSceneParticle::ProcessUpdatedAndRemovedHandles(TArray<TSharedPtr<FChaosVDExtractedGeometryDataHandle>>& OutExtractedGeometryDataHandles)
{
	for (TArray<TSharedRef<FChaosVDMeshDataInstanceHandle>>::TIterator MeshDataHandleRemoveIterator = MeshDataHandles.CreateIterator(); MeshDataHandleRemoveIterator; ++MeshDataHandleRemoveIterator)
	{
		TSharedRef<FChaosVDMeshDataInstanceHandle>& ExistingMeshDataHandle = *MeshDataHandleRemoveIterator;

		bool bExists = false;

		// TODO: This search is n2, but I didn't see this as bottleneck. We should check if it is worth adding this to a TSet, or implementing the < operator so we can sort the array and do a binary search
		// (avoiding the need to allocate a new container) 
		for (TArray<TSharedPtr<FChaosVDExtractedGeometryDataHandle>>::TIterator HandleRemoveIterator = OutExtractedGeometryDataHandles.CreateIterator(); HandleRemoveIterator; ++HandleRemoveIterator)
		{
			const TSharedPtr<FChaosVDExtractedGeometryDataHandle> GeometryDataHandle = *HandleRemoveIterator;
			const TSharedRef<FChaosVDExtractedGeometryDataHandle> ExistingComponentGeometryDataHandle = ExistingMeshDataHandle->GetGeometryHandle();

			if (GeometryDataHandle && *GeometryDataHandle == *ExistingMeshDataHandle->GetGeometryHandle())
			{
				bExists = true;

				// Although the geometry is the same, we need to copy over all the new data on the updated handle
				// Otherwise the ptr to the root implicit object or the Shape Instance Index will be outdated 
				*ExistingMeshDataHandle->GetGeometryHandle() = *GeometryDataHandle;

				// If we have a CVD Geometry Component for this handle, just remove it from the list as it means we don't need to re-create it
				HandleRemoveIterator.RemoveCurrent();
				break;
			}
		}

		if (!bExists)
		{
			if (IChaosVDGeometryComponent* AsGeometryComponent = Cast<IChaosVDGeometryComponent>(ExistingMeshDataHandle->GetMeshComponent()))
			{
				AsGeometryComponent->RemoveMeshInstance(ExistingMeshDataHandle);
			}

			MeshDataHandleRemoveIterator.RemoveCurrent();
		}		
	}
}

void FChaosVDSceneParticle::UpdateGeometry(const Chaos::FConstImplicitObjectPtr& InImplicitObject, EChaosVDActorGeometryUpdateFlags OptionsFlags)
{
	if (EnumHasAnyFlags(OptionsFlags, EChaosVDActorGeometryUpdateFlags::ForceUpdate))
	{
		bIsGeometryDataGenerationStarted = false;
	}

	if (bIsGeometryDataGenerationStarted)
	{
		return;
	}

	if (!ParticleDataPtr)
	{
		return;
	}

	if (!InImplicitObject.IsValid())
	{
		return;
	}

	const TSharedPtr<FChaosVDScene> ScenePtr = SceneWeakPtr.Pin();
	if (!ScenePtr.IsValid())
	{
		return;
	}

	const TSharedPtr<FChaosVDGeometryBuilder> GeometryGenerator = ScenePtr->GetGeometryGenerator().Pin();
	if (!GeometryGenerator.IsValid())
	{
		return;
	}

	const int32 ObjectsToGenerateNum = InImplicitObject->CountLeafObjectsInHierarchyImpl();

	// If the new implicit object is empty, then we can just clear all the mesh components and early out
	if (ObjectsToGenerateNum == 0)
	{
		VisitGeometryInstances([this](const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle)
		{
			if (IChaosVDGeometryComponent* AsGeometryComponent = Cast<IChaosVDGeometryComponent>(MeshDataHandle->GetMeshComponent()))
			{
				AsGeometryComponent->RemoveMeshInstance(MeshDataHandle);
			}
		});

		MeshDataHandles.Reset();
		return;
	}
	
	TArray<TSharedPtr<FChaosVDExtractedGeometryDataHandle>> OutExtractedGeometryDataHandles;
	OutExtractedGeometryDataHandles.Reserve(ObjectsToGenerateNum);

	// Heightfields need to be created as Static meshes and use normal Static Mesh components because we need LODs for them due to their high triangle count
	const bool bHasToUseStaticMeshComponent = Chaos::VisualDebugger::Cvars::bForceStaticMeshComponentUse || FChaosVDGeometryBuilder::DoesImplicitContainType(InImplicitObject, Chaos::ImplicitObjectType::HeightField);
	constexpr int32 LODsToGenerateNum = 3;
	constexpr int32 LODsToGenerateNumForInstancedStaticMesh = 0;

	GeometryGenerator->CreateMeshesFromImplicitObject(InImplicitObject, OutExtractedGeometryDataHandles, ParticleDataPtr->CollisionDataPerShape.Num(), bHasToUseStaticMeshComponent ? LODsToGenerateNum : LODsToGenerateNumForInstancedStaticMesh);

	// This should not happen in theory, but there might be some valid situations where it does. Adding an ensure to catch them and then evaluate if it is really an issue (if it is not I will remove the ensure later on). 
	if (!ensure(ObjectsToGenerateNum == OutExtractedGeometryDataHandles.Num()))
	{
		UE_LOG(LogChaosVDEditor, Warning, TEXT("[%s] Geometry objects being generated doesn't match the number of objects in the implicit object | Expected [%d] | Being generated [%d] | Particle Actor [%s]"), ANSI_TO_TCHAR(__FUNCTION__), ObjectsToGenerateNum, OutExtractedGeometryDataHandles.Num(), *GetDisplayName());
	}

	// Figure out what geometry was removed, and destroy their components as needed. Also, if a geometry is already generated an active, remove it from the geometry to generate list
	ProcessUpdatedAndRemovedHandles(OutExtractedGeometryDataHandles);

	if (OutExtractedGeometryDataHandles.Num() > 0)
	{
		for (const TSharedPtr<FChaosVDExtractedGeometryDataHandle>& ExtractedGeometryDataHandle : OutExtractedGeometryDataHandles)
		{
			//TODO: Time Slice component creation
			TSharedPtr<FChaosVDMeshDataInstanceHandle> MeshDataInstance;

			if (bHasToUseStaticMeshComponent)
			{
				MeshDataInstance = GeometryGenerator->CreateMeshDataInstance<UChaosVDStaticMeshComponent>(*ParticleDataPtr.Get(), ExtractedGeometryDataHandle);
			}
			else
			{
				MeshDataInstance = GeometryGenerator->CreateMeshDataInstance<UChaosVDInstancedStaticMeshComponent>(*ParticleDataPtr.Get(), ExtractedGeometryDataHandle);
			}

			if (!MeshDataInstance)
			{
				UE_LOG(LogChaosVDEditor, Error, TEXT("[%s] Failed To Create mesh data instance for [%s]"), ANSI_TO_TCHAR(__FUNCTION__), *GetDisplayName());
				continue;
			}

			const UMeshComponent* CreatedMeshComponent = MeshDataInstance->GetMeshComponent();
			if (!CreatedMeshComponent)
			{
				UE_LOG(LogChaosVDEditor, Error, TEXT("[%s] Failed To Create mesh component for [%s]"), ANSI_TO_TCHAR(__FUNCTION__), *GetDisplayName());
				continue;
			}

			// If we have a valid transform data, we need to update our instance with it as the mesh component is not part of this actor (and event if it is, we don't use the actor transform anymore)
			if (ParticleDataPtr && ParticleDataPtr->ParticlePositionRotation.HasValidData())
			{
				const FVector TargetLocation = CachedSimulationTransform.TransformPosition(ParticleDataPtr->ParticlePositionRotation.MX);
				const FQuat TargetRotation = CachedSimulationTransform.GetRotation() * ParticleDataPtr->ParticlePositionRotation.MR;

				FTransform ParticleTransform;
				ParticleTransform.SetLocation(TargetLocation);
				ParticleTransform.SetRotation(TargetRotation);

				MeshDataInstance->SetWorldTransform(ParticleTransform);
			}

			MeshDataHandles.Add(MeshDataInstance.ToSharedRef());
		}

		// Ensure that visibility and colorization is up to date after updating this Particle's Geometry
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility);
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Coloring);
		EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Geometry);

		bIsGeometryDataGenerationStarted = true;
	}
}

void FChaosVDSceneParticle::UpdateGeometry(uint32 NewGeometryHash, EChaosVDActorGeometryUpdateFlags OptionsFlags)
{
	if (const TSharedPtr<FChaosVDScene>& ScenePtr = SceneWeakPtr.Pin())
	{
		if (const Chaos::FConstImplicitObjectPtr& Geometry = ScenePtr->GetUpdatedGeometry(NewGeometryHash))
		{
			UpdateGeometry(Geometry, OptionsFlags);
		}
	}
}

FBox FChaosVDSceneParticle::GetComponentsBoundingBox() const
{
	FBox BoundingBox = FBox(ForceInitToZero);
	if (ParticleDataPtr)
	{
		FBoxSphereBounds::Builder BoundsBuilder;

		for (const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle : MeshDataHandles)
		{
			if (const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshDataHandle->GetMeshComponent()))
			{
				if (const UStaticMesh* Mesh = StaticMeshComponent->GetStaticMesh())
				{
					BoundsBuilder += Mesh->GetBounds().TransformBy(MeshDataHandle->GetWorldTransform());
				}
			}
		}

		// Geometry might not be generated yet, so we need a placeholder box so the Focus on object feature works
		if (!BoundsBuilder.IsValid())
		{
			return BoundingBox.ExpandBy(10.0f).MoveTo(ParticleDataPtr->ParticlePositionRotation.MX);
		}
		else
		{
			BoundingBox = FBoxSphereBounds(BoundsBuilder).GetBox();
		}
	}

	return BoundingBox;
}

TConstArrayView<TSharedPtr<FChaosVDParticlePairMidPhase>> FChaosVDSceneParticle::GetCollisionData()
{
	if (const TArray<TSharedPtr<FChaosVDParticlePairMidPhase>>* MidPhases = GetCollisionMidPhasesArray())
	{
		return *MidPhases;
	}
	return TConstArrayView<TSharedPtr<FChaosVDParticlePairMidPhase>>();
}

bool FChaosVDSceneParticle::HasCollisionData()
{
	if (const TArray<TSharedPtr<FChaosVDParticlePairMidPhase>>* MidPhases = GetCollisionMidPhasesArray())
	{
		return MidPhases->Num() > 0;
	}

	return false;
}

FName FChaosVDSceneParticle::GetProviderName()
{
	return ParticleDataPtr ? FName(ParticleDataPtr->DebugName) : NAME_None;
}

void FChaosVDSceneParticle::UpdateMeshInstancesSelectionState()
{
	TSharedPtr<FChaosVDMeshDataInstanceHandle> CurrentSelectedGeometry = CurrentSelectedGeometryInstance.Pin();
	const bool bIsOwningParticleSelectedInEditor = IsSelected();
	VisitGeometryInstances([this, bIsOwningParticleSelectedInEditor, CurrentSelectedGeometry](const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle)
	{
		const bool bShouldSelectInstance = bIsOwningParticleSelectedInEditor ? (CurrentSelectedGeometry ? CurrentSelectedGeometryInstance == MeshDataHandle : true) : false;

		MeshDataHandle->SetIsSelected(bShouldSelectInstance);
	});
}

void FChaosVDSceneParticle::GetCharacterGroundConstraintData(TArray<TSharedPtr<FChaosVDCharacterGroundConstraint>>& OutConstraintsFound)
{
	if (const TArray<TSharedPtr<FChaosVDConstraintDataWrapperBase>>* Constraints = GetCharacterGroundConstraintArray())
	{
		OutConstraintsFound.Reserve(Constraints->Num());

		for (const TSharedPtr<FChaosVDConstraintDataWrapperBase>& Constraint : *Constraints)
		{
			OutConstraintsFound.Add(StaticCastSharedPtr<FChaosVDCharacterGroundConstraint>(Constraint));
		}
	}
}

bool FChaosVDSceneParticle::HasCharacterGroundConstraintData()
{
	if (const TArray<TSharedPtr<FChaosVDConstraintDataWrapperBase>>* Constraints = GetCharacterGroundConstraintArray())
	{
		return Constraints->Num() > 0;
	}

	return false;
}

const TArray<TSharedPtr<FChaosVDParticlePairMidPhase>>* FChaosVDSceneParticle::GetCollisionMidPhasesArray() const
{
	if (!ParticleDataPtr.IsValid())
	{
		return nullptr;
	}

	const TSharedPtr<FChaosVDScene> ScenePtr = SceneWeakPtr.Pin();
	if (!ScenePtr.IsValid())
	{
		return nullptr;
	}

	if (AChaosVDSolverInfoActor* SolverInfoActor = ScenePtr->GetSolverInfoActor(ParticleDataPtr->SolverID))
	{
		if (const UChaosVDSolverCollisionDataComponent* CollisionDataComponent = SolverInfoActor->GetCollisionDataComponent())
		{
			return CollisionDataComponent->GetMidPhasesForParticle(ParticleDataPtr->ParticleIndex, EChaosVDParticlePairSlot::Any);
		}
	}

	return nullptr;
}

const TArray<TSharedPtr<FChaosVDConstraintDataWrapperBase>>* FChaosVDSceneParticle::GetCharacterGroundConstraintArray() const
{
	if (!ParticleDataPtr.IsValid())
	{
		return nullptr;
	}

	const TSharedPtr<FChaosVDScene> ScenePtr = SceneWeakPtr.Pin();
	if (!ScenePtr.IsValid())
	{
		return nullptr;
	}

	if (AChaosVDSolverInfoActor* SolverInfoActor = ScenePtr->GetSolverInfoActor(ParticleDataPtr->SolverID))
	{
		if (const UChaosVDSolverCharacterGroundConstraintDataComponent* ConstraintDataComponent = SolverInfoActor->GetCharacterGroundConstraintDataComponent())
		{
			return ConstraintDataComponent->GetConstraintsForParticle(ParticleDataPtr->ParticleIndex, EChaosVDParticlePairSlot::Primary);
		}
	}

	return nullptr;
}

void FChaosVDSceneParticle::UpdateShapeDataComponents()
{
	VisitGeometryInstances([this](const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle)
	{
		if (ParticleDataPtr)
		{
			FChaosVDGeometryComponentUtils::UpdateCollisionDataFromShapeArray(ParticleDataPtr->CollisionDataPerShape, MeshDataHandle);
		}
	});

	EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility);
	EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::CollisionData);
}

void FChaosVDSceneParticle::ApplyPendingTransformData()
{
	VisitGeometryInstances([this](const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle)
	{
		MeshDataHandle->SetWorldTransform(PendingParticleTransform);
	});

	EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Transform);
}

void FChaosVDSceneParticle::SetParent(const TSharedPtr<FChaosVDBaseSceneObject>& NewParent)
{
	FChaosVDBaseSceneObject::SetParent(NewParent);

	EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::TEDS);
}

void FChaosVDSceneParticle::UpdateGeometryComponentsVisibility()
{
	VisitGeometryInstances([this](const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle)
	{
		if (ParticleDataPtr)
		{
			FChaosVDGeometryComponentUtils::UpdateMeshVisibility(MeshDataHandle, *ParticleDataPtr.Get(), IsVisible());
		}
	});
	
	EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility);
	
	if (TSharedPtr<FChaosVDScene> ScenePtr = SceneWeakPtr.Pin())
	{
		ScenePtr->RequestUpdate();
	}
}

void FChaosVDSceneParticle::UpdateGeometryColors()
{
	VisitGeometryInstances([this](const TSharedRef<FChaosVDMeshDataInstanceHandle>& MeshDataHandle)
	{
		if (ParticleDataPtr)
		{
			FChaosVDGeometryComponentUtils::UpdateMeshColor(MeshDataHandle, *ParticleDataPtr.Get(), GetIsServerParticle());
		}
	});
	
	EnumRemoveFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Coloring);
}

void FChaosVDSceneParticle::SetIsActive(bool bNewActive)
{
	if (bIsActive != bNewActive)
	{
		bIsActive = bNewActive;

		if (bNewActive)
		{
			RemoveHiddenFlag(EChaosVDHideParticleFlags::HiddenByActiveState);
		}
		else
		{
			AddHiddenFlag(EChaosVDHideParticleFlags::HiddenByActiveState);
		}

		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::TEDS);
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Active);
	}
}

void FChaosVDSceneParticle::AddHiddenFlag(EChaosVDHideParticleFlags Flag)
{
	bool bOldIsVisible = IsVisible();

	EnumAddFlags(HideParticleFlags, Flag);

	if (bOldIsVisible != IsVisible())
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility);
	}
}

void FChaosVDSceneParticle::RemoveHiddenFlag(EChaosVDHideParticleFlags Flag)
{
	bool bOldIsVisible = IsVisible();

	EnumRemoveFlags(HideParticleFlags, Flag);

	if (bOldIsVisible != IsVisible())
	{
		EnumAddFlags(DirtyFlags, EChaosVDSceneParticleDirtyFlags::Visibility);
	}
}
