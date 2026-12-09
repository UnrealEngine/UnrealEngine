// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

struct FSlateDynamicImageBrush;

namespace UE::AssetProvenance { struct FManifestThumbnail; }

namespace UE::AssetProvenanceUI
{
/** A fixed-size tile showing a manifest's thumbnail, or a placeholder when there is none or it cannot be decoded. */
class SIngredientThumbnail : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SIngredientThumbnail) {}
	SLATE_END_ARGS()

	/** @param InThumbnail Null shows the placeholder. */
	void Construct(const FArguments& InArgs, const TSharedPtr<const AssetProvenance::FManifestThumbnail>& InThumbnail);

private:

	/** The decoded image, owned for as long as it is displayed. Null when showing the placeholder. */
	TSharedPtr<FSlateDynamicImageBrush> Brush;
};
}
