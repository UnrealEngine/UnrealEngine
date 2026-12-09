// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeIKCVars.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"

namespace UE::RelativeIK
{
#if WITH_EDITOR
	static TAutoConsoleVariable<float> CVarBlendScale(
		TEXT("a.RelativeIKOps.BlendOps"),
		1.0f,
		TEXT("Editor only. Scales relative ik op effects, set to 0 to disable in editor"));
#endif //WITH_EDITOR

	float GetEditorBlendScale()
	{
#if WITH_EDITOR
		return FMath::Clamp(CVarBlendScale.GetValueOnAnyThread(), 0.0f, 1.0f);
#else
		return 1.0f;
#endif //WITH_EDITOR
	}
}
