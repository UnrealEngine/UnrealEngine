// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "DetailLayoutBuilder.h"
#include "IDetailCustomization.h"
#include "MovieGraphPSDOutputNode.h"

class FMovieGraphPSDNodeCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShared<FMovieGraphPSDNodeCustomization>();
	}

	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override
	{
		CustomizeDetails(*DetailBuilder);
	}

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
	{
		const TArray<TWeakObjectPtr<UMovieGraphImageSequenceOutputNode_MultiLayerPSD>> MultiLayerNodes =
			DetailBuilder.GetObjectsOfTypeBeingCustomized<UMovieGraphImageSequenceOutputNode_MultiLayerPSD>();
		if (MultiLayerNodes.IsEmpty())
		{
			return;
		}

		DetailBuilder.HideProperty(DetailBuilder.GetProperty(
			GET_MEMBER_NAME_CHECKED(UMovieGraphImageSequenceOutputNode_PSD, bCompositeOntoFinalImage)));
		DetailBuilder.HideProperty(DetailBuilder.GetProperty(
			GET_MEMBER_NAME_CHECKED(UMovieGraphImageSequenceOutputNode_PSD, BurnInFileNameFormat)));
	}
};

#endif	// WITH_EDITOR
