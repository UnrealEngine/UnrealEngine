// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Math/MathFwd.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleScene;
struct FViewTransform;

/** 
 * Transforms the source scene in view box space into the target scene in viewport space according to the given view transform.
 * The target must be a copy of the source. In other words, the change ids must match (i.e. have the same structure). 
 */
UE_API void ViewTransformScene(FDoodleScene& OutTarget, const FDoodleScene& InSource, const FViewTransform& InViewTransform);

/**
 * Transforms the source scene in viewport space into the target scene in view box space according to the given view transform.
 * The target must be a copy of the source. In other words, the change ids must match (i.e. have the same structure). 
 */
UE_API void ViewInverseTransformScene(FDoodleScene& OutTarget, const FDoodleScene& InSource, const FViewTransform& InViewTransform);

} // UE::Doodle

#undef UE_API
