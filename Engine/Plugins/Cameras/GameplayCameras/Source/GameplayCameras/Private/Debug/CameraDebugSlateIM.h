// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayCameras.h"

#if UE_GAMEPLAY_CAMERAS_DEBUG
#ifdef WITH_SLATEIM

#include "SlateIM.h"
#include "SlateIMWidgetBase.h"
#include "Containers/StringView.h"

namespace UE::Cameras
{
	class FCameraSystemEvaluator;
}

/** Window widget for gameplay cameras debugger */
class FGameplayCamerasSlateIMDebugWindow : public FSlateIMNomadTabBase
{
	using Super = FSlateIMNomadTabBase;
	using FCameraSystemEvaluator = UE::Cameras::FCameraSystemEvaluator;

public:

	FGameplayCamerasSlateIMDebugWindow(FCameraSystemEvaluator& EvaluatorIn, FStringView Title, FStringView Command);

	virtual void DrawContent(float DeltaTime) override;

private:

	// Debug window is directly owned by its evaluator, so no danger of a dangling pointer
	FCameraSystemEvaluator& CameraSystemEvaluator;
};

#endif // #ifdef WITH_SLATEIM
#endif // #if UE_GAMEPLAY_CAMERAS_DEBUG