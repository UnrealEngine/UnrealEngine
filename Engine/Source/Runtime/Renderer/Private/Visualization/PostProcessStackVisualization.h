// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UniquePtr.h"

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

namespace UE::Renderer::PostProcessStack::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
