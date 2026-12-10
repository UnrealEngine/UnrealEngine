// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"

/**
* Stereoscopic rendering passes.  FULL implies stereoscopic rendering isn't enabled for this pass
* PRIMARY implies the view needs its own pass, while SECONDARY implies the view can be instanced
*/
enum class EStereoscopicPass
{
	eSSP_FULL,
	eSSP_PRIMARY,
	eSSP_SECONDARY
};

/** Returns true if this pass is for a stereo eye view */
inline bool IsStereoEyePass(EStereoscopicPass Pass)
{
	return Pass != EStereoscopicPass::eSSP_FULL;
}

/**
* Helper enum to identify eye view indices.
*/
enum EStereoscopicEye : int32
{
	eSSE_MONOSCOPIC = INDEX_NONE,
	eSSE_LEFT_EYE = 0,
	eSSE_RIGHT_EYE = 1,
	eSSE_LEFT_EYE_SIDE = 2,
	eSSE_RIGHT_EYE_SIDE = 3,
};
