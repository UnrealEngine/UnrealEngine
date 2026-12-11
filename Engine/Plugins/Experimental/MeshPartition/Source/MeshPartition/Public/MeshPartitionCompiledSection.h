// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshPartitionGridSettings.h"
#include "MeshPartitionCompiledSection.generated.h"

#define UE_API MESHPARTITION_API

class UStaticMesh;
class UTexture;
class FWorldPartitionActorDescInstance;
class URuntimeVirtualTexture;
class UMaterialCacheVirtualTexture;

namespace UE::MeshPartition
{
class AMeshPartition;
class UMeshPartitionDefinition;
class UMeshPartitionStaticMeshComponent;
class FCompiledSectionActorDesc;
class UMeshPartitionCollisionComponent;
struct FStaticMeshDescriptor;

/**
* MegaMesh property keys injected in ActorDescs.
*/
namespace MegaMeshCompiledSectionProperties
{
	MESHPARTITION_API extern const FName MegaMeshCompiledSectionVersion;	// Version number
	MESHPARTITION_API extern const int32 CurrentVersion;					// Current Version
	MESHPARTITION_API extern const FName CurrentVersionFName;			// Current Version
} // MegaMeshCompiledSectionProperties

/**
* Describes the build and settings that produced a compiled section
* Used to track invalidation of old sections, and also filtering of different build variants for platforms
*/
USTRUCT()
struct FCompiledSectionBuildInfo
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	friend class FCompiledSectionActorDesc;
#endif // WITH_EDITORONLY_DATA

public:
	// Uniquely identifies the build job that produced this section.
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition", meta = (NoResetToDefault))
	FGuid BuildKey;

	// Name of the Build Variant that produced this section.
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition", meta = (NoResetToDefault))
	FName BuildVariantName;

	// Definition used to build this section (asset reference)
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FTopLevelAssetPath MegaMeshDefinitionPath;

	// list of ModifierPaths for each base modifier in this compiled section
	// Untracked: modifiers are editor-only, so these paths must not create cook/AssetRegistry soft package dependencies.
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition", meta = (Untracked))
	TArray<FSoftObjectPath> BaseModifierPaths;

	// hash of ALL of the Modifiers affecting this compiled section (base modifiers and non-base modifiers) -- used to detect changes to modifier settings
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FGuid ModifiersHash;

	// package names for all asset dependencies, gathered from modifiers affecting this section
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	TArray<FName> PackageDependencies;

	// hash of ALL of the Packages affecting this compiled section (detects if any package has changed)
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FGuid PackageHash;

#if WITH_EDITORONLY_DATA
	// partial hash of each individual package dependency, useful to debug invalidation behaviors
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	TArray<uint32> PackageChecksums;
#endif // WITH_EDITORONLY_DATA

	// hash of ALL Modifier Paths affecting this compiled section -- used by PackageHash to detect when a modifier is added or removed
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FGuid ModifierSetHash;

	// class names for all modifier classes used to construct this compiled section
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	TArray<FName> ClassDependencies;

	// hash of the MegaMeshClassVersion for each class in the list above -- used to detect when modifier class implementations are changed
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FGuid ClassHash;

#if WITH_EDITORONLY_DATA
	// partial hash of each individual class dependency, useful to debug invalidation behaviors
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	TArray<uint32> ClassChecksums;
#endif // WITH_EDITORONLY_DATA

	// hash of the general MegaMeshDefinition and specific BuildVariant settings that produced this compiled section
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FGuid BuildVariantHash;

	// Path to the AMeshPartition actor this was built for.
	// Always stored as an editor-world path (PIE mangling stripped UE::MeshPartition::EditorUtils::GetEditorMeshPartitionPath).
	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FSoftObjectPath MegaMeshPath;

	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	FGuid SectionDescriptorHash;

private:
	// transient cache of the mega mesh definition pointer (converted from the MegaMeshDefinitionPath)
	mutable const UMeshPartitionDefinition* MegaMeshDefinition;

public:
	void Serialize(FArchive& Ar); // NOTE: this is only used by the compiled section actor descriptor serialization
	bool operator== (const FCompiledSectionBuildInfo& Other) const;
	MESHPARTITION_API bool TargetsSameCompiledSectionAs(const FCompiledSectionBuildInfo& Other) const;
	MESHPARTITION_API bool SetMegaMeshDefinition(const UMeshPartitionDefinition* Definition);
	MESHPARTITION_API const UMeshPartitionDefinition* GetMegaMeshDefinition() const;
};

struct FCompiledSectionDescriptor
{
	MeshPartition::FCompiledSectionBuildInfo Info;

	// the world partition actor desc GUID for the compiled section actor
	FGuid ActorDescGuid;

	// the path to this compiled section
	FSoftObjectPath ActorPath;

	// construct from the world partition actor desc properties
	MESHPARTITION_API static bool BuildFromActorDescInstance(const FWorldPartitionActorDescInstance& InActorDescInstance, FCompiledSectionDescriptor& OutCompiledSectionDescriptor);
};

/**
 * Registers a component that was added to a section actor after the actor was spawned or loaded.
 * Registration is skipped while the actor's own components are not registered yet.
 * The component would then register along with the rest of the actor's components when the level is added to the world.
 */
MESHPARTITION_API void RegisterComponentIfOwnerRegistered(UActorComponent* InComponent);

/**
* Material instance assigned to a compiled section.
*
* This is not a plain UMaterialInstanceConstant on purpose: the texture override cleanup that runs when a material
* instance is saved (r.Material.CleanupTextureOverrides) drops every texture override whose parameter is not
* reachable in the parent material graph, and exempts subclasses because they carry parameters injected by code.
*/
UCLASS(MinimalAPI)
class UCompiledSectionMaterialInstance : public UMaterialInstanceConstant
{
	GENERATED_BODY()
};

/**
* This is the equivalent of APreviewSection but used in the final game client.
* Sections are built during the cook process, producing assets (StaticMesh, Collisions, MetaData), and are part of the MeshPartition.
*/
UCLASS(MinimalAPI)
class ACompiledSection : public AActor
{
	GENERATED_BODY()
	
public:	
	UE_API ACompiledSection();

	// UObject Implementation
	UE_API virtual void Serialize(FArchive& Ar) override;
	UE_API virtual bool NeedsLoadForTargetPlatform(const class ITargetPlatform* TargetPlatform) const override;
	// End UObject Implementation

	// AActor Implementation
	UE_API virtual void PreRegisterAllComponents() override;
	UE_API virtual void PostRegisterAllComponents() override;
	UE_API virtual void PostUnregisterAllComponents() override;
	virtual bool IsRuntimeOnly() const override { return true; }
#if WITH_EDITOR
	UE_API virtual TUniquePtr<FWorldPartitionActorDesc> CreateClassActorDesc() const override;
	UE_API virtual void GetActorDescProperties(FPropertyPairsMap& PropertyPairsMap) const override;
	UE_API virtual void GetStreamingBounds(FBox& OutRuntimeBounds, FBox& OutEditorBounds) const override;
	UE_API virtual TArray<UActorComponent*> GetHLODRelevantComponents() const override;
#endif // WITH_EDITOR
	// End AActor Implementation

	TArray<TObjectPtr<UMeshPartitionStaticMeshComponent>>& GetMeshComponents() { return MeshComponents; }
	const TArray<TObjectPtr<UMeshPartitionStaticMeshComponent>>& GetMeshComponents() const { return MeshComponents; }

	TArray<TObjectPtr<UMeshPartitionCollisionComponent>>& GetCollisionComponents() { return CollisionComponents; }
	const TArray<TObjectPtr<UMeshPartitionCollisionComponent>>& GetCollisionComponents() const { return CollisionComponents; }

	UE_API TArray<TObjectPtr<UStaticMesh>> GetStaticMeshes() const;
	UE_API void AddStaticMesh(UStaticMesh* InStaticMesh, const FStaticMeshDescriptor& InDescriptor);

	UE_API void AddCollisionComponent(UMeshPartitionCollisionComponent* InCollisionComponent);

	UE_API UStaticMesh* GetFarFieldMesh() const;
	UE_API void SetFarFieldMesh(UStaticMesh* InStaticMesh);

	UE_API void SetParent(const AMeshPartition* InMegaMesh);
	UE_API AMeshPartition* GetParentMegaMesh() const;

	void SetMaterialInstance(UMaterialInstanceConstant* InMaterialInstance) { MaterialInstance = InMaterialInstance; }
	UMaterialInstanceConstant* GetMaterialInstance() const { return MaterialInstance; }
	UE_DEPRECATED(5.8, "Use the version which also takes an InTexcoordROIMax")
	void SetChannelData(TConstArrayView<uint8> InChannelTable, const FVector2f& InTexcoordDesc)
	{
		SetChannelData(InChannelTable, InTexcoordDesc, FVector2f::One());
	}
	UE_API void SetChannelData(TConstArrayView<uint8> InChannelTable, const FVector2f& InTexcoordDesc, const FVector2f& InTexcoordROIMax);
	UE_API void SetChannelTexture(UTexture* InChannelTexture);
	UTexture* GetChannelTexture() { return ChannelTexture; }
	FVector2f GetChannelTexcoordDesc() const { return ChannelTexcoordDesc; }
	const TArray<uint8>& GetChannelTable() const { return ChannelTable; }
	UE_API void UpdateVirtualTextureSettings();
	UE_API void SetupChannelDataOnChildPrimitiveComponents();
	
	UE_API void SetMaterialCacheResolution(const FIntPoint& TileCount, float WorldUnitsPerUV);
	UE_API void RecreateMaterialCacheTextures();
	const TArray<TObjectPtr<UMaterialCacheVirtualTexture>>& GetMaterialCacheTextures() const { return MaterialCacheTextures; }
	UE_API void SetMaterialCacheField(UMaterialCacheField* InField);

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Material Cache")
	UMaterialCacheField* GetMaterialCacheField() const { return MaterialCacheField; }

	/**
	* Get/Set the Build info, describing the build and settings that produced this compiled section
	*/
	const MeshPartition::FCompiledSectionBuildInfo& GetBuildInfo() const { return BuildInfo; }
	void SetBuildInfo(const MeshPartition::FCompiledSectionBuildInfo& InBuildInfo) { BuildInfo = InBuildInfo; }

#if WITH_EDITOR
	void SetIsPlaceholder(bool bInIsPlaceholder) { bIsPlaceholder = bInIsPlaceholder; }
	void SetPlaceholderBounds(const FBox& Bounds) { check(bIsPlaceholder); PlaceholderBounds = Bounds; }
	const FBox& GetPlaceholderBounds() const { return PlaceholderBounds; }
	void SetPlaceholderCutBounds(const FBox& Bounds) { check(bIsPlaceholder); PlaceholderCutBounds = Bounds; }
	const FBox& GetPlaceholderCutBounds() const { return PlaceholderCutBounds; }
	bool IsPlaceholder() const { return bIsPlaceholder; }

	UE_API bool ShouldBeLoadedForPlatform(const class ITargetPlatform* TargetPlatform) const;
#endif // WITH_EDITOR

	UE_API void SetRuntimeVirtualTextures(const TArray<TObjectPtr<URuntimeVirtualTexture>>& InRVTs);

private:
	UE_API void ForAllPrimitiveComponents(TFunctionRef<bool(UPrimitiveComponent*)> InFunc) const;

private:
	UPROPERTY(VisibleAnywhere, Category="MeshPartition")
	TArray<TObjectPtr<UMeshPartitionStaticMeshComponent>> MeshComponents;

	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	TArray<TObjectPtr<UMeshPartitionCollisionComponent>> CollisionComponents;

	/** Fallback component for virtual texture rendering, this is a stop-gap solution, will be removed later */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> VirtualTextureFallbackMeshComponents;

	UPROPERTY(VisibleAnywhere, Category = "MeshPartition")
	TObjectPtr<UStaticMeshComponent> FarFieldMeshComponent;

	UPROPERTY()
	TSoftObjectPtr<AMeshPartition> Parent;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceConstant> MaterialInstance;
	
	UPROPERTY(EditAnywhere, Category = "Rendering")
	TObjectPtr<UTexture> ChannelTexture;

	UPROPERTY(VisibleAnywhere, Category = "MeshPartition", meta = (NoResetToDefault))
	MeshPartition::FCompiledSectionBuildInfo BuildInfo;

	UPROPERTY()
	FVector2f ChannelTexcoordDesc;
	
	// Max corner of the channel texture UVs (in normalized space) populated with channel data.
	UPROPERTY()
	FVector2f ChannelTexcoordROIMax = FVector2f::One();

	UPROPERTY()
	TArray<uint8> ChannelTable;
	
	UPROPERTY()
	FIntPoint MaterialCacheTileCount = FIntPoint(1, 1);

	/** World units covered by one material cache UV unit */
	UPROPERTY()
	float MaterialCacheWorldUnitsPerUV = 0.0f;

	/** All allocated material cache textures */
	UPROPERTY(Experimental)
	TArray<TObjectPtr<UMaterialCacheVirtualTexture>> MaterialCacheTextures;

	/** Volumetric field shared by every material cache texture */
	UPROPERTY(Experimental)
	TObjectPtr<UMaterialCacheField> MaterialCacheField;

#if WITH_EDITORONLY_DATA
	// Indicate that this compiled section was created during PIE to be a placeholder for a missing compiled section, that needs to be built on the fly.
	UPROPERTY()
	bool bIsPlaceholder = false;

	UPROPERTY()
	FBox PlaceholderBounds;

	// Box to cut the section mesh built for this placeholder to, or invalid if no cut is needed.
	UPROPERTY()
	FBox PlaceholderCutBounds = FBox(ForceInit);
#endif // WITH_EDITOR
};
} // namespace UE::MeshPartition

DEFINE_ACTORDESC_TYPE(UE::MeshPartition::ACompiledSection, UE::MeshPartition::FCompiledSectionActorDesc);

#undef UE_API
