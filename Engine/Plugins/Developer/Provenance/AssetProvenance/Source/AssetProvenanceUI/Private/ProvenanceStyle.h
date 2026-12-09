// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/SlateStyle.h"

namespace UE::AssetProvenanceUI
{
/** Fonts, colors and spacing of the provenance widgets. Registered with FSlateStyleRegistry while it exists. */
class FProvenanceStyle final : public FSlateStyleSet
{
public:

	static FProvenanceStyle& Get();

	virtual ~FProvenanceStyle() override;

private:

	FProvenanceStyle();
};
}
