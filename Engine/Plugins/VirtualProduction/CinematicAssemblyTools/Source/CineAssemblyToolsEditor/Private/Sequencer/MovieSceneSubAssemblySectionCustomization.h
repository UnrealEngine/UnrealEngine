// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

struct FAssetData;

/** Detail Customization for UMovieSceneSubAssemblySection */
class FSubAssemblySectionDetailCustomization : public IDetailCustomization
{
public:
	/** Makes a new instance of this customization for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance();

	//~ Begin IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization interface */

private:
	/** Determines whether the input asset should be filtered out of the Assembly Template asset picker */
	bool OnShouldFilterAsset(const FAssetData& InAssetData);
};
