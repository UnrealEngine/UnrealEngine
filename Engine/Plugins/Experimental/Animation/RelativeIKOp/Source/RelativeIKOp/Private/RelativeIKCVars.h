// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

namespace UE::RelativeIK
{
	// Editor-only scale on OpBlendAlpha for both relative ops (a.RelativeIKOps.BlendOps); 1 outside the editor
	float GetEditorBlendScale();
}
