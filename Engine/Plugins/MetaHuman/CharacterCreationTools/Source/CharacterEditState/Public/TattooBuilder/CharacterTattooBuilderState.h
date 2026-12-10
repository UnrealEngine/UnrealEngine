// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "CharacterTattooBuilderState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

class UTexture2D;

/** How a layer is placed. */
UENUM(BlueprintType)
enum class ECharacterTattooBuilderLayerKind : uint8
{
	/** Placed on a surface's 2D authoring UV layout (centre/size/rotation in UV units). */
	UV,
	/** Projected onto the skin from a surface anchor (size in cm); may cover several surfaces (neck seam). */
	Stamp,
};

/**
 * UV placement. Coordinates follow the prototype: origin top-left, V down, unit atlas [0,1]².
 * Center may lie outside [0,1] (partly off-atlas layers are clipped, not refused).
 */
USTRUCT(meta = (PythonType))
struct FCharacterTattooBuilderUVPlacement
{
	GENERATED_BODY()

	/** Surface the layer is authored on: a key of UCharacterTattooBuilderConfig::Surfaces (e.g. "Body", "Face"). */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FName Surface;

	/** Layer centre in the surface's authoring UV space (Body: TattooUV, Face: native UV0). */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FVector2D Center = FVector2D(0.5, 0.5);

	/** Width/height in UV units, > 0. */
	UPROPERTY(EditAnywhere, Category = "Tattoo", meta = (ClampMin = "0.0001"))
	FVector2D Size = FVector2D(0.15, 0.15);

	/** Clockwise in the V-down canvas, degrees; not normalized (scripts may pass any finite value). */
	UPROPERTY(EditAnywhere, Category = "Tattoo", meta = (Units = "Degrees"))
	float RotationDegrees = 0.f;

	bool operator==(const FCharacterTattooBuilderUVPlacement&) const = default;
};

/**
 * Where a stamp sits on the skin: a triangle + barycentric of a surface's UCharacterTattooBuilderSurfaceData, plus the
 * stamp frame. Resolved against the surface data revision; a revision mismatch marks the stamp unresolved (shown, not dropped).
 */
USTRUCT(meta = (PythonType))
struct FCharacterTattooBuilderSurfaceAnchor
{
	GENERATED_BODY()

	/** Surface (config key) whose surface data the triangle indexes. */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FName Surface;

	/** Revision (content hash) of the surface data the anchor was made on. */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FString SurfaceRevision;

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	int32 Triangle = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FVector Barycentric = FVector(1.0 / 3.0);

	/** Orthonormal stamp frame in reference (bind-pose) space, cm. Handedness is det(Right, Up, Normal) (±1). */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FVector Right = FVector::RightVector;

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FVector Up = FVector::UpVector;

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FVector Normal = FVector::ForwardVector;

	bool operator==(const FCharacterTattooBuilderSurfaceAnchor&) const = default;
};

/** How far a stamp may spread. */
UENUM(BlueprintType)
enum class ECharacterTattooBuilderStampScope : uint8
{
	/** Across every connected skin surface (Face + Body over the neck seam). Default for new stamps. */
	Skin,
	/** Only the anchor's surface (prototype schema 2 behaviour). */
	PrimarySurface,
};

/** Projected stamp. Sizes in cm; limits come from the config (prototype: 0.1..60 cm, depth 0.1..20 cm, facing 0.1..0.9). */
USTRUCT(meta = (PythonType))
struct FCharacterTattooBuilderStamp
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FCharacterTattooBuilderSurfaceAnchor Anchor;

	UPROPERTY(EditAnywhere, Category = "Tattoo", meta = (Units = "Centimeters"))
	FVector2D SizeCm = FVector2D(12.0, 12.0);

	/** Projection depth (prototype default: clamp(max(w,h) * 0.3, 0.3, 15)). */
	UPROPERTY(EditAnywhere, Category = "Tattoo", meta = (Units = "Centimeters"))
	float DepthCm = 3.6f;

	/**
	 * In-plane rotation around Anchor.Normal, degrees, counter-clockwise in the projector frame (prototype convention;
	 * the opposite sign of UV layers, which rotate clockwise on the V-down canvas). Kept as-is for parity.
	 */
	UPROPERTY(EditAnywhere, Category = "Tattoo", meta = (Units = "Degrees"))
	float RotationDegrees = 0.f;

	/** Minimum facing (dot of skin normal and projector axis); faded over +0.2 (smoothstep). */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	float MinFacing = 0.25f;

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	ECharacterTattooBuilderStampScope Scope = ECharacterTattooBuilderStampScope::Skin;

	bool operator==(const FCharacterTattooBuilderStamp&) const = default;
};

/** One layer of the shared stack. Addressed by Id, never by index. */
USTRUCT(meta = (PythonType))
struct FCharacterTattooBuilderLayer
{
	GENERATED_BODY()

	/** Stable identity; survives reorder, undo and saving. Duplicate gets a new Id. */
	UPROPERTY(VisibleAnywhere, Category = "Tattoo")
	FGuid Id;

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FString Name = TEXT("Tattoo");

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	ECharacterTattooBuilderLayerKind Kind = ECharacterTattooBuilderLayerKind::UV;

	/** Hard reference: artwork is a dependency of the character. Missing artwork shows as missing, never swapped. */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	TObjectPtr<UTexture2D> Artwork;

	/** 0..1. */
	UPROPERTY(EditAnywhere, Category = "Tattoo", meta = (ClampMin = "0", ClampMax = "1"))
	float Opacity = 1.f;

	UPROPERTY(EditAnywhere, Category = "Tattoo")
	bool bVisible = true;

	/** UI/edit hint: resizing keeps the aspect ratio. Not a render input. */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	bool bAspectLocked = true;

	/** Valid when Kind == UV. */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FCharacterTattooBuilderUVPlacement UV;

	/** Valid when Kind == Stamp. */
	UPROPERTY(EditAnywhere, Category = "Tattoo")
	FCharacterTattooBuilderStamp Stamp;

	bool operator==(const FCharacterTattooBuilderLayer&) const = default;

	/** Whether the layer contributes pixels (visible, opacity > 0, artwork set). */
	UE_API bool Contributes() const;

	/**
	 * Structural checks of this layer, independent of any config (valid Id, finite numbers, Size > 0, Opacity in [0,1],
	 * kind-specific fields set). Shared by FCharacterTattooBuilderState::Validate and the tool. OutError names the problem.
	 */
	UE_API bool Validate(FText& OutError) const;

	/** "'Rose' (7C3E1A2B...)": how error texts name a layer. */
	UE_API FText Describe() const;
};

/** Persistent tattoo state of a character; the only saved tattoo data in tier 1. Stored on the asset. */
USTRUCT(meta = (PythonType))
struct FCharacterTattooBuilderState
{
	GENERATED_BODY()

	/** Bottom to top. Read-only to editors and scripts: the tattoo tool is the only thing that edits a state. */
	UPROPERTY(VisibleAnywhere, Category = "Tattoo")
	TArray<FCharacterTattooBuilderLayer> Layers;

	bool operator==(const FCharacterTattooBuilderState&) const = default;

	/** True when there are no layers (an explicitly configured character may have zero). */
	UE_API bool IsEmpty() const;

	UE_API const FCharacterTattooBuilderLayer* FindLayer(const FGuid& InId) const;
	UE_API FCharacterTattooBuilderLayer* FindLayer(const FGuid& InId);
	UE_API int32 IndexOfLayer(const FGuid& InId) const;

	/**
	 * Structural checks independent of any config: unique valid Ids, finite numbers, Size > 0, Opacity in [0,1],
	 * Kind-specific fields set. Config limits are checked by the tool. Returns false and the first problem.
	 */
	UE_API bool Validate(FText& OutError) const;

	/** One-line description for logging. */
	UE_API FString ToString() const;
};

#undef UE_API
