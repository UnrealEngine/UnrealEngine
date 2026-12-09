// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalAnimationRetargetMethod.h"

#include "SceneGraph.skeletal_animation_retarget_method_base.gen.ipp"
#include "SceneGraph.skeletal_animation_retarget_method.gen.ipp"
#include "SceneGraph.translation_retarget_method.gen.ipp"
#include "UAF/AnimOps/UAFTranslationRetargetAnimOp.h"

namespace verse
{

SKELETAL_ANIMATION_RETARGET_METHOD_IMPL()
TRANSLATION_RETARGET_METHOD_IMPL()

TInstancedStruct<UE::UAF::FUAFRetargetMethodDesc> translation_retarget_method::CreateMethodDesc() const
{
	return TInstancedStruct<UE::UAF::FUAFRetargetMethodDesc>::Make<UE::UAF::FUAFTranslationRetargetMethodDesc>();
}

}
