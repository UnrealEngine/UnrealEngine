// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/EnumClassFlags.h"
#include "Primitives/DoodleArrow.h"
#include "Primitives/DoodleEllipse.h"
#include "Primitives/DoodleFreeLine.h"
#include "Primitives/DoodleLasso.h"
#include "Primitives/DoodleLine.h"
#include "Primitives/DoodleRectangle.h"
#include "Primitives/DoodleTriangle.h"
#include "UObject/Object.h"
#include "DoodleScene.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/** Types of change to a scene */
enum class ESceneChangeType : uint8
{
	None = 0,

	/** The scene transforms of primitives changed. */
	Transform = 1 << 0,

	/** Anything may have changed, so it counts as every type of change */
	Unknown = 0xFF,

	/** Types of change that affect the geometry change id */
	Geometry = Unknown & ~Transform,
};
ENUM_CLASS_FLAGS(ESceneChangeType);

/**
 * Contains all the primitives of a drawing.
 * The space the primitive points are in belongs to whatever views the scene, so that several scenes can share one view box.
 */
USTRUCT()
struct FDoodleScene
{
	GENERATED_BODY()

	/** Changes with every change to the scene */
	FGuid GetChangeId() const
	{
		return ChangeId;
	}

	/** Changes with every geometry change to the scene. */
	UE_API FGuid GetGeometryChangeId() const;

	UE_API void MarkDirty(ESceneChangeType InChangeType = ESceneChangeType::Unknown);

	/** Returns the number of bytes allocated by the arrays of all the primitives */
	UE_API SIZE_T GetAllocatedSize() const;

	UPROPERTY()
	FDoodleLines Lines;

	UPROPERTY()
	FDoodleFreeLines FreeLines;

	UPROPERTY()
	FDoodleLassos Lassos;

	UPROPERTY()
	FDoodleEllipses Ellipses;

	UPROPERTY()
	FDoodleRectangles Rectangles;

	UPROPERTY()
	FDoodleTriangles Triangles;

	UPROPERTY()
	FDoodleArrows Arrows;

private:
	UPROPERTY()
	FGuid ChangeId;

	/** Caches the id of the last change that affected geometry. If invalid, GetGeometryChangeId() returns ChangeId instead. */
	UPROPERTY()
	FGuid GeometryChangeId;
};

/** Wrapper object for the scene */
UCLASS(MinimalAPI)
class UDoodleSceneObject : public UObject
{
	GENERATED_BODY()

public:
	UE_API const FDoodleScene& GetScene() const;
	UE_API FDoodleScene& GetSceneMutable();

	float GetGlobalOpacity() const
	{
		return GlobalOpacity;
	}
	UE_API void SetGlobalOpacity(float InGlobalOpacity);

	//~ Begin UObject
	UE_API virtual bool IsEditorOnly() const override;
	//~ End UObject

	static UE_API FName GetGlobalOpacityPropertyName();

private:
	/** Not transacted with the object. Transacted via UE::Doodle::FSceneChange instead. */
	UPROPERTY(NonTransactional)
	FDoodleScene Scene;

	UPROPERTY(EditAnywhere, Interp, Transient, Category="Doodle", meta=(ClampMin = "0", ClampMax = "1"))
	float GlobalOpacity = 1.f;
};

} // UE::Doodle

#undef UE_API
