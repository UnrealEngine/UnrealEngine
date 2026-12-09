// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
//#include "MeshPartitionComponentBackedTarget.h"
#include "TargetInterfaces/DynamicMeshCommitter.h"
#include "TargetInterfaces/DynamicMeshProvider.h"
#include "TargetInterfaces/MaterialProvider.h"
#include "TargetInterfaces/MeshDescriptionProvider.h"
#include "TargetInterfaces/PhysicsDataSource.h"
#include "ToolTargets/SceneComponentToolTarget.h"
#include "UObject/Object.h"
#include "MeshPartitionChannel.h"
#include "MeshPartitionChannelCollection.h"
#include "MeshPartitionChannelPreview.h"
#include "MeshPartitionEditRegionHighlight.h"
#include "MeshPartitionSavedPreviewSectionsVisibility.h"
#include "Modifiers/MeshPartitionEditableModifierBase.h" // FEditWeightChannelInfo
#include "OrientedBoxTypes.h"

#include "MeshPartitionModifierToolTarget.generated.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

class UTexture;
class UMaterialInstanceDynamic;

namespace UE::Geometry
{
class FDynamicMesh3;
}

namespace UE::MeshPartition
{
class UMeshPartitionEditorComponent;
class UMeshProviderModifier;
class UModifierComponent;
class APreviewSection;
class FMeshData;

/**
* UToolTarget specialization that supports viewing megamesh modifiers by extracting
* the mesh as it exists after the modifier is applied
*/
UCLASS(Transient, MinimalAPI)
class UModifierToolTarget :
	public USceneComponentToolTarget,
	public IDynamicMeshProvider,
	public IMaterialProvider,
	public IPhysicsDataSource,
	public IMeshPartitionChannelPreviewProvider
{
	GENERATED_BODY()
	
public:
	UE_API void Initialize(MeshPartition::UModifierComponent* ModifierComponent);

	// UObject
	UE_API virtual void BeginDestroy() override;

	// IDynamicMeshProvider implementation
	UE_API virtual Geometry::FDynamicMesh3 GetDynamicMesh() override;

	// IMaterialProvider implementation
	UE_API int32 GetNumMaterials() const override;
	UE_API UMaterialInterface* GetMaterial(int32 InMaterialIndex) const override;
	UE_API void GetMaterialSet(FComponentMaterialSet& OutMaterialSet, bool bInPreferAssetMaterials) const override;
	UE_API virtual bool CommitMaterialSetUpdate(const FComponentMaterialSet& InMaterialSet, bool bInApplyToAsset) override;	

	// IPhysicsDataSource implementation
	UE_API virtual UBodySetup* GetBodySetup() const override;
	UE_API virtual IInterface_CollisionDataProvider* GetComplexCollisionProvider() const override;

	// UToolTarget
	UE_API virtual bool IsValid() const override;

	// USceneComponentToolTarget
	UE_API virtual void SetOwnerVisibility(bool bInVisible) const override;
	
	// IMeshPartitionChannelPreviewProvider implementation
	UE_API virtual void ConfigurePreviewForRendering(UPrimitiveComponent* PrimitiveComponent) const override;
	UE_API virtual void UpdateChannelPreviewTexture(const Geometry::FDynamicMesh3& InPreviewMesh) override;

	void UpdateRenderTextureForPreview(const Geometry::FDynamicMesh3& PreviewMesh);
protected:
	UE_API void BuildModifiedMeshUpToTarget(Geometry::FDynamicMesh3& OutResultMesh, bool bIncludeTargetModifier = false);

	UE_API virtual TArray<Geometry::FOrientedBox3d> GetBounds() const;
	UE_API virtual TArray<MeshPartition::UModifierComponent*> GetModifiersToProcess() const;
protected:
	UPROPERTY()
	TObjectPtr<MeshPartition::UModifierComponent> TargetModifier = nullptr;
	UPROPERTY()
	mutable TArray<TWeakObjectPtr<MeshPartition::APreviewSection>> PreviewSections;

	UPROPERTY()
	FMeshPartitionChannelPreview ChannelPreview;

	template <typename KeyType, typename ValueType>
	using TWeakObjectPtrKeyMap = TMap<KeyType, ValueType, FDefaultSetAllocator, TWeakObjectPtrMapKeyFuncs<KeyType, ValueType>>;

	mutable TWeakObjectPtrKeyMap<TWeakObjectPtr<MeshPartition::APreviewSection>, TWeakObjectPtr<AActor>> PreviewActors;

private:
	// Hides a base section's current preview section and, unless showing only the editing region,
	// spawns its surrounding-context cut-out preview. Bound to OnPreviewSectionReassignment while
	// this target has hidden its sections, and also invoked directly.
	void HandlePreviewSectionReassigned(MeshPartition::UMeshProviderModifier* InModifier, MeshPartition::APreviewSection* InPreviewSection) const;

	// Reacts to the per-user Show Editing Region Only setting changing while an edit session is active.
	void HandleShowEditingRegionOnlyChanged(bool bShowEditingRegionOnly) const;

	// When using SetOwnerVisibility, we hide all base sections that were entangled with our preview sections. This
	//  keeps track of them so that we can unhide them.
	mutable TArray<TWeakObjectPtr<MeshPartition::UMeshProviderModifier>> HiddenBaseSections;

	// Set while this target has hidden all preview sections for a show-editing-region-only edit session.
	mutable FSavedPreviewSectionsVisibility SavedPreviewSectionsVisibility;

	// Bound to the settings change delegate while this target has hidden its sections.
	mutable FDelegateHandle SettingsChangedHandle;

	// Grays out everything but the tool's preview while this target has hidden its sections and the setting is on.
	mutable FEditRegionHighlight EditRegionHighlight;
};

/**
* UToolTarget specialization that supports editing megamesh modifiers by extracting
* the mesh as it exists before or after the modifier is applied
*/
UCLASS(Transient, MinimalAPI)
class UEditableModifierToolTarget : 
	public MeshPartition::UModifierToolTarget,
	public IDynamicMeshCommitter
{
	GENERATED_BODY()
	
public:
	// IDynamicMeshProvider implementation
	UE_API virtual Geometry::FDynamicMesh3 GetDynamicMesh() override;
	
	// IDynamicMeshCommitter implementation
	UE_API virtual void CommitDynamicMesh(const Geometry::FDynamicMesh3& InMesh, const FDynamicMeshCommitInfo& InCommitInfo) override;
	using IDynamicMeshCommitter::CommitDynamicMesh; // unhide the other overload

protected:
	UE_API virtual TArray<Geometry::FOrientedBox3d> GetBounds() const override;
	UE_API virtual TArray<MeshPartition::UModifierComponent*> GetModifiersToProcess() const override;

private:
	UE_API void RecordChannelsFromEarlierModifiers(const Geometry::FDynamicMesh3& InBuiltMesh);

	// Attaches the built values of the modifier's composable channels to the edit mesh. Call before PrepareForEdit.
	UE_API void AttachBuiltChannelValues(const MeshPartition::UEditableModifierBase& InModifier, Geometry::FDynamicMesh3& InOutEditMesh);

	// Sets the edit mesh's weight channels to their built values. Stores the values commit needs in the attached attribute.
	UE_API void ComposeEditChannels(TConstArrayView<float> InVertexProjectionScales, Geometry::FDynamicMesh3& InOutEditMesh);

	// Converts a committed mesh's weight channels from built values back to stored values. Removes the attached attributes.
	UE_API void RestoreStoredChannelValues(Geometry::FDynamicMesh3& InOutCommitMesh) const;

private:
	TArray<FName> ChannelsFromEarlierModifiers;

	// Channels shown as built values on the edit mesh.
	TArray<MeshPartition::FEditWeightChannelInfo> ComposedChannels;
};

// -------------------------------------------------------------------------------------------------------------------------

UCLASS(Transient, MinimalAPI)
class UModifierToolTargetFactory : public UToolTargetFactory
{
	GENERATED_BODY()
public:

	UE_API virtual bool CanBuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements) const override;

	UE_API virtual UToolTarget* BuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements) override;
};

// -------------------------------------------------------------------------------------------------------------------------

UCLASS(Transient, MinimalAPI)
class UEditableModifierToolTargetFactory : public UToolTargetFactory
{
	GENERATED_BODY()
public:

	UE_API virtual bool CanBuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements) const override;

	UE_API virtual UToolTarget* BuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements) override;
};
} // namespace UE::MeshPartition

#undef UE_API
