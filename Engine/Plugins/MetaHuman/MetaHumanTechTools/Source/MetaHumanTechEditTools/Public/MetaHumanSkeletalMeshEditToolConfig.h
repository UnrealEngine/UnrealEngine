// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"

// Engine
#include "Engine/DataAsset.h"

// MetaHumanTechEditTools
#include "MetaHumanSkeletalMeshEditTool.h"

#include "MetaHumanSkeletalMeshEditToolConfig.generated.h"

#define UE_API METAHUMANTECHEDITTOOLS_API

class IDNAReader;
class UDNA;
class USkeletalMesh;
class UTexture2D;

/**
 * ParametricModel uses body model paths for sculpting; FixedMeshSet selects prebuilt bodies without a solver.
 */
UENUM()
enum class EMetaHumanIdentityBodyMode : uint8
{
	/** Parametric body identity model — the body shape is solved from body parameters and is sculptable. */
	ParametricModel,
	/** A fixed, curated catalog of body meshes the user selects from — no parametric shape editing. */
	FixedMeshSet,
};

/**
 * Coordinate orientation of the head model. Mirrors the engine's EMetaHumanCharacterOrientation, which is not
 * reflected and so cannot be a UPROPERTY; converted back when the init params are produced.
 */
UENUM()
enum class EMetaHumanIdentityHeadOrientation : uint8
{
	Y_UP UMETA(DisplayName = "Y Up"),
	Z_UP UMETA(DisplayName = "Z Up"),
};

/**
 * One selectable body in a fixed body mesh set. Carries its UI presentation alongside the mesh.
 */
USTRUCT()
struct FMetaHumanIdentityBodyMesh
{
	GENERATED_BODY()

	/** Stable identifier used to persist and restore the selection, so it survives reordering of the array. */
	UPROPERTY(EditAnywhere, Category = "Body")
	FName Name;

	/** User-facing label shown in the body picker. */
	UPROPERTY(EditAnywhere, Category = "Body")
	FText DisplayName;

	/** The body skeletal mesh. */
	UPROPERTY(EditAnywhere, Category = "Body")
	TSoftObjectPtr<USkeletalMesh> Mesh;

	/**
	 * Adapts the face neck without a body solver; must match CombinedBodyDna topology and use the MergeHeadAndBody body
	 * skeleton.
	 * Bind-pose sync copies only combined-archetype joint names, excluding additional bones.
	 */
	UPROPERTY(EditAnywhere, Category = "Body")
	TSoftObjectPtr<USkeletalMesh> CombinedMesh;

	/** Optional thumbnail shown in the body picker; may be unset. */
	UPROPERTY(EditAnywhere, Category = "Body")
	TSoftObjectPtr<UTexture2D> Thumbnail;
};

/**
 * Defines archetype DNA, head orientation, and models: face always uses a solver; BodyMode selects a solver or fixed catalog.
 * Shares models while loaded; DNA uses rename/cook-safe assets, and ML filesystem paths use ResolveDirectory.
 */
UCLASS(MinimalAPI, BlueprintType)
class UMetaHumanSkeletalMeshEditToolConfig : public UDataAsset
{
	GENERATED_BODY()

public:

	// ============================== FACE IDENTITY (parametric — every character class) ==============================

	/**
	 * ML template model directory used to build the face identity solver. May be absolute, to load the model
	 * from anywhere on disk, or relative, to resolve against the owning plugin's content directory.
	 */
	UPROPERTY(EditAnywhere, Category = "Face Identity")
	FDirectoryPath FaceIdentityModelDir;

	/** Face archetype DNA — the base head shape the solver starts from. Required. */
	UPROPERTY(EditAnywhere, Category = "Face Identity")
	TSoftObjectPtr<UDNA> FaceArchetypeDna;

	/**
	 * Combined body+head DNA used to align the head model to the body neck seam. Required even in fixed
	 * mesh-set mode, because the FACE solver still needs a body reference to align against.
	 */
	UPROPERTY(EditAnywhere, Category = "Face Identity")
	TSoftObjectPtr<UDNA> CombinedBodyDna;

	/** Coordinate orientation of the head model. */
	UPROPERTY(EditAnywhere, Category = "Face Identity")
	EMetaHumanIdentityHeadOrientation HeadOrientation = EMetaHumanIdentityHeadOrientation::Y_UP;

	/** Archetype face skeletal mesh the generated head starts from; also supplies the face physics asset. */
	UPROPERTY(EditAnywhere, Category = "Face Identity")
	TSoftObjectPtr<USkeletalMesh> FaceArchetypeMesh;

	// ============================== BODY IDENTITY ==============================

	/** Whether the body shape is solved and sculptable, or fixed to a selection from BodyMeshSet. */
	UPROPERTY(EditAnywhere, Category = "Body Identity")
	EMetaHumanIdentityBodyMode BodyMode = EMetaHumanIdentityBodyMode::ParametricModel;

	/** ML template model directory for the body identity solver. Parametric mode only - fixed mode builds no body solver. */
	UPROPERTY(EditAnywhere, Category = "Body Identity|Parametric",
		meta = (EditCondition = "BodyMode==EMetaHumanIdentityBodyMode::ParametricModel", EditConditionHides))
	FDirectoryPath BodyIdentityModelDir;

	/** Fixed-compatibility (legacy) bodies directory used by the body solver. Parametric mode only. */
	UPROPERTY(EditAnywhere, Category = "Body Identity|Parametric",
		meta = (EditCondition = "BodyMode==EMetaHumanIdentityBodyMode::ParametricModel", EditConditionHides))
	FDirectoryPath LegacyBodiesDir;

	/** Optional body archetype DNA. When unset, the built models carry no body archetype reader. Parametric mode only. */
	UPROPERTY(EditAnywhere, Category = "Body Identity|Parametric",
		meta = (EditCondition = "BodyMode==EMetaHumanIdentityBodyMode::ParametricModel", EditConditionHides))
	TSoftObjectPtr<UDNA> BodyArchetypeDna;

	/** Archetype body skeletal mesh the generated body starts from; also supplies the body physics asset. */
	UPROPERTY(EditAnywhere, Category = "Body Identity|Parametric",
		meta = (EditCondition = "BodyMode==EMetaHumanIdentityBodyMode::ParametricModel", EditConditionHides))
	TSoftObjectPtr<USkeletalMesh> BodyArchetypeMesh;

	/** Catalog of selectable body meshes. The user picks one; the shape itself is not editable. */
	UPROPERTY(EditAnywhere, Category = "Body Identity|Fixed",
		meta = (EditCondition = "BodyMode==EMetaHumanIdentityBodyMode::FixedMeshSet", EditConditionHides, TitleProperty = "Name"))
	TArray<FMetaHumanIdentityBodyMesh> BodyMeshSet;

	/** Body selected when the character has no persisted choice; names a BodyMeshSet entry. */
	UPROPERTY(EditAnywhere, Category = "Body Identity|Fixed",
		meta = (EditCondition = "BodyMode==EMetaHumanIdentityBodyMode::FixedMeshSet", EditConditionHides,
			GetOptions = "GetBodyMeshSetNames"))
	FName DefaultBodyMesh;

public:

	/** Returns the BodyMeshSet keys for the DefaultBodyMesh picker. */
	UFUNCTION()
	TArray<FName> GetBodyMeshSetNames() const;

	/** Returns the entry in BodyMeshSet matching InName, or null when no entry has that name. */
	UE_API const FMetaHumanIdentityBodyMesh* FindBodyMesh(FName InName) const;

	/** Returns the entry in BodyMeshSet matching DefaultBodyMesh, or null when it names no entry. */
	UE_API const FMetaHumanIdentityBodyMesh* FindDefaultBodyMesh() const;

	/** Loads and returns the default body's combined head+body mesh, or null when unset or unresolvable. */
	USkeletalMesh* LoadDefaultBodyCombinedMesh() const;

	/** Loads the combined body DNA and returns its reader, or null when it is unset or fails to load. */
	UE_API TSharedPtr<IDNAReader> LoadCombinedBodyDnaReader() const;

	/**
	 * Loads the face archetype synchronously and returns its skeleton path for DNA builds.
	 * Warns and returns empty if the mesh cannot load or has no skeleton.
	 */
	FSoftObjectPath GetFaceArchetypeSkeletonPath() const;

	/**
	 * Loads the body archetype synchronously and returns its skeleton path for DNA builds.
	 * Warns and returns empty if the mesh cannot load or has no skeleton.
	 */
	FSoftObjectPath GetBodyArchetypeSkeletonPath() const;

	/**
	 * Shares cached models; reload for config edits and check IsValid for missing data/init failures.
	 * FixedMeshSet leaves Body and BodyArchetypeDna null.
	 */
	UE_API TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> GetOrBuildIdentityModels() const;

	/**
	 * Resolves one of this config's directory fields to a usable filesystem path. An absolute path is returned
	 * unchanged; a relative or empty path resolves against the content directory of the plugin that owns this
	 * config asset, falling back to the project content directory.
	 */
	FString ResolveDirectory(const FDirectoryPath& InDirectory) const;

private:

	/** Resolves an authored path against the owning plugin's (or the project's) content directory. */
	FString ResolvePath(const FString& InPath) const;

	/** Builds CachedIdentityModels from this config's data; leaves it null (and logs) on any failure. */
	void BuildIdentityModels() const;

	/** Lazily-built shared solver models. Transient, not serialized; mutable for the const lazy accessor. */
	mutable TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> CachedIdentityModels;
};

#undef UE_API
