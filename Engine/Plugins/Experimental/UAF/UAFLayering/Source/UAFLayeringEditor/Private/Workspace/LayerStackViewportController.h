// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UAF/Viewport/UAFViewportControllerBase.h"

namespace UE::UAF::LayeringEditor
{
	class FLayerStackViewportController : public Editor::FUAFViewportControllerBase
	{
	protected:
		virtual bool ApplyAsset(UUAFComponent* InComponent, UObject* InAsset) const override;
	};
}
