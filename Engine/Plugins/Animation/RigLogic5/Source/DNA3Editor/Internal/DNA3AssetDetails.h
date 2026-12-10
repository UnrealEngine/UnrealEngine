// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

class UDNA3Asset;

// One row of the Content category: at its top level, or under the group Group names.
struct FDNA3AssetDetailsRow
{
	FText Name;
	FText Value;
	// Empty for a row at the category's top level.
	FText Group;
	// The group's tooltip and its rows'; empty for a row at the top level.
	FText ToolTip;
};

// Adds a Content category to a UDNA3Asset's details: each fragment, under its DNA3 asset, with its units
// and, of a whole image, the objects of every type it defines, read through the dna3 views. Edits MinLOD and
// MaxLOD, the default's and each platform's, as dropdowns of the rig's own LODs.
class FDNA3AssetDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	// One row for an asset with no image (its refusal) or a locked one (being read); else one a fragment, by its
	// asset's and its own id, and of a whole image one an object type it defines: a streamed image's objects lie
	// in units no gate validated where the panel reads. Then the group of the running platform's LOD limit: one row
	// a span of rig LODs the limit treats alike, in order: those below its Minimum LOD, those it evaluates at their
	// own LOD, those above its Maximum LOD; a rig of no LODs has none.
	DNA3EDITOR_API static TArray<FDNA3AssetDetailsRow> MakeRows(const UDNA3Asset& Asset);

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};
