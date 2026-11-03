// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "Math/MathFwd.h"
#include "Templates/FunctionFwd.h"

#define UE_API DOODLE_API

struct FGuid;

namespace UE::Doodle
{

struct FDoodleBrushStyles;
struct FDoodlePrimitiveDescs;
struct FDoodleScene;
struct FDoodleSceneTransforms;
struct FErasePath;
struct FEraserStyle;

/** Returns the total number of primitives across all primitive containers of the scene. */
UE_API int32 GetPrimitiveCount(const FDoodleScene& InScene);

/**
 * Appends other scene primitive data into the target scene.
 * @remark this does not transform the points between view box spaces. This would need to be done separately.
 * @return true if the operation was carried out
 */
UE_API bool AppendPrimitives(FDoodleScene& InOutTargetScene, FDoodleScene&& InOtherScene);

/** 
 * Removes all the primitives matching the given ids.
 * Returns true if any primitive was removed.
 */
UE_API bool RemovePrimitives(FDoodleScene& InOutTargetScene, const TSet<FGuid>& InPrimitiveIds);

/**
 * Offsets the scene transforms of the primitives matching the given ids.
 * The offset should be in the view box space of the scene.
 * Returns true if any primitive's scene transform was changed.
 */
UE_API bool OffsetPrimitives(FDoodleScene& InOutTargetScene, const TSet<FGuid>& InPrimitiveIds, FVector2f InOffset);

/**
 * Erases the area along each path from its primitive, with the eraser of the given id and style. The paths are in the view box space of the scene.
 * Paths of primitives the scene doesn't have are skipped. The erased area moves with each primitive.
 * Returns true if the scene changed.
 */
UE_API bool ErasePrimitives(FDoodleScene& InOutTargetScene, const FGuid& InEraserId, TConstArrayView<FErasePath> InPaths, const FEraserStyle& InStyle);

/** Resets all primitives of the scene, preserving its view box. */
UE_API void ResetPrimitives(FDoodleScene& InOutScene);

/** Visits the primitive descs of each primitive container structure of the scene. */
UE_API void ForEachPrimitiveDescs(const FDoodleScene& InScene, TFunctionRef<void(const FDoodlePrimitiveDescs&)> InFunc);

/** Visits the brush styles of each primitive container structure of the scene. */
UE_API void ForEachBrushStyles(const FDoodleScene& InScene, TFunctionRef<void(const FDoodleBrushStyles&)> InFunc);

/** Visits the brush styles of each primitive container structure of the scene. Requires target and source to have the same geometry change id. */
UE_API void ForEachBrushStyles(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FDoodleBrushStyles&, const FDoodleBrushStyles&)> InFunc);

/** Visits the scene transforms of each primitive container structure of the scene. */
UE_API void ForEachSceneTransforms(const FDoodleScene& InScene, TFunctionRef<void(const FDoodleSceneTransforms&)> InFunc);

/** Visits the scene transforms of each primitive container structure of the scene. Requires target and source to have the same geometry change id. */
UE_API void ForEachSceneTransforms(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FDoodleSceneTransforms&, const FDoodleSceneTransforms&)> InFunc);

/** Transforms the points in a source scene to a target with the given transform functor. Requires target and source to have the same geometry change id. */
UE_API void TransformScenePoints(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FVector2f&, FVector2f)> InTransform);

/** Transforms the vectors in a source scene to a target with the given transform functor. Requires target and source to have the same geometry change id. */
UE_API void TransformSceneVectors(FDoodleScene& OutTarget, const FDoodleScene& InSource, TFunctionRef<void(FVector2f&, FVector2f)> InTransform);

} // UE::Doodle

#undef UE_API
