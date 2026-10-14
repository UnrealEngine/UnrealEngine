// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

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

/**
 * Contains all the primitives of a drawing.
 * The space the primitive points are in belongs to whatever views the scene, so that several scenes can share one view box.
 */
USTRUCT()
struct FDoodleScene
{
	GENERATED_BODY()

	FGuid GetChangeId() const
	{
		return ChangeId;
	}
	UE_API void MarkDirty();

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
