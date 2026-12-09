// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainersFwd.h"
#include "DoodleEllipseEraser.h"
#include "DoodleFreeLineEraser.h"
#include "DoodleLassoEraser.h"
#include "DoodleLineEraser.h"
#include "DoodleRectangleEraser.h"
#include "DoodleTriangleEraser.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Primitives/DoodleStroke.h"
#include "UObject/StructOpsTypeTraits.h"
#include "DoodleEraser.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/** Run of an eraser's path over one primitive */
struct FEraseRun
{
	/** Id of the primitive to erase from */
	FGuid PrimitiveId;

	/** Index of the run's first point in the path */
	int32 FirstPoint = 0;

	/** Number of points in the run */
	int32 PointCount = 0;
};

/** Path of an eraser, and its runs over the primitives it erases */
struct FErasePath
{
	/** Points along the path, in the view box space of the scene */
	TArray<FVector2f> Points;

	/** Multiple of the eraser's width at each point: one per point, or empty for the eraser's width throughout */
	TArray<float> Scales;

	/** Runs of the path over the primitives it erases. A primitive can have several runs. */
	TArray<FEraseRun> Runs;
};

/** Contains the erasers of a scene, in one struct of arrays for each eraser shape */
USTRUCT()
struct FDoodleErasers
{
	GENERATED_BODY()

	/** Returns the total number of erasers of all shapes */
	int32 Num() const
	{
		return Lines.Num() + FreeLines.Num() + Lassos.Num() + Ellipses.Num() + Rectangles.Num() + Triangles.Num();
	}

	UE_API void Append(FDoodleErasers&& InOther);

	/** Returns the number of bytes allocated by the arrays of the erasers */
	UE_API SIZE_T GetAllocatedSize() const;

	UE_API void PostSerialize(const FArchive& Ar);

	UPROPERTY()
	FDoodleLineErasers Lines;

	UPROPERTY()
	FDoodleFreeLineErasers FreeLines;

	UPROPERTY()
	FDoodleLassoErasers Lassos;

	UPROPERTY()
	FDoodleEllipseErasers Ellipses;

	UPROPERTY()
	FDoodleRectangleErasers Rectangles;

	UPROPERTY()
	FDoodleTriangleErasers Triangles;

private:
	/** Ids of the free line erasers in older saves */
	UPROPERTY()
	TArray<FGuid> Ids_DEPRECATED;

	/** Ids of the primitives the free line erasers erase in older saves */
	UPROPERTY()
	TArray<FGuid> PrimitiveIds_DEPRECATED;

	/** Strokes of the free line erasers in older saves */
	UPROPERTY()
	FDoodleStrokes Strokes_DEPRECATED;

	/** Widths of the free line erasers in older saves */
	UPROPERTY()
	TArray<float> BrushSizes_DEPRECATED;

	/** Opacities of the free line erasers in older saves */
	UPROPERTY()
	TArray<float> Opacities_DEPRECATED;

	/** Hardnesses of the free line erasers in older saves */
	UPROPERTY()
	TArray<float> Hardnesses_DEPRECATED;
};

} // UE::Doodle

template<>
struct TStructOpsTypeTraits<UE::Doodle::FDoodleErasers> : public TStructOpsTypeTraitsBase2<UE::Doodle::FDoodleErasers>
{
	enum
	{
		WithPostSerialize = true,
	};
};

#undef UE_API
