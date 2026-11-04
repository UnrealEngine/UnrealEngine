// Copyright Epic Games, Inc. All Rights Reserved.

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
