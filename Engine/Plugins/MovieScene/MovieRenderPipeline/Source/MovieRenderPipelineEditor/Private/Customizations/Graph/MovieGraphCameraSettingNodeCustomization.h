// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"

class SMovieGraphModifierCollectionsList;
class UMovieGraphCameraSettingNode;

/**
 * Customize how the Camera Settings node appears in the details panel. A Collections section (the collection picker and the list of chosen
 * collections) is shown at the top of the details panel. It's disabled unless the node renders the cameras in collections.
 */
class FMovieGraphCameraSettingNodeCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** The name of the details category that holds the collection picker and the list of chosen collections. */
	static const FName CollectionsCategoryName;

	/**
	 * Returns true if the Collections section should be enabled for InNode, ie, if the node's collections are used
	 * (UMovieGraphCameraSettingNode::UsesOwnRenderCameraCollections()).
	 */
	static bool AreCollectionsEnabled(const UMovieGraphCameraSettingNode* InNode);

protected:
	//~ Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	//~ End IDetailCustomization interface

private:
	/** The list of chosen collections. */
	TSharedPtr<SMovieGraphModifierCollectionsList> CollectionsList;
};
