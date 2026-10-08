// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UAF/Viewport/UAFViewportControllerBase.h"

#define UE_API UAFANIMNODEEDITOR_API

namespace UE::UAF::AnimNodeEditor
{

// Hosts the previewed asset as a single anim node instead of letting the asset factory pick a host
class FUAFAnimNodeViewportController : public Editor::FUAFViewportControllerBase
{
protected:
	UE_API virtual bool CanRunAsset(const UObject* InAsset) const override;
	UE_API virtual bool ApplyAsset(UUAFComponent* InComponent, UObject* InAsset) const override;
};

}

#undef UE_API
