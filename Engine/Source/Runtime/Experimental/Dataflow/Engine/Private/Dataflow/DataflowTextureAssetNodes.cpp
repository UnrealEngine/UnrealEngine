// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowTextureAssetNodes.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Engine/Texture2D.h"

namespace UE::Dataflow
{
	void RegisterTextureAssetNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowTextureTerminalNode);
	}
}

namespace DataflowTextureAssetNodes::Private
{
	void UpdateTexture2DFromImage(UTexture2D& InTexture, const FImage& InImage)
	{
		// convert to the BGRA8
		FImage ConvertedImage(InImage);
		ConvertedImage.ChangeFormat(ERawImageFormat::Type::BGRA8, EGammaSpace::Linear);

#if WITH_EDITOR
		InTexture.PreEditChange(nullptr);
#endif

#if WITH_EDITORONLY_DATA
		InTexture.Source.Init(ConvertedImage);
#endif
		InTexture.UpdateResource();

#if WITH_EDITOR
		InTexture.PostEditChange();
#endif
	}
}


////////////////////////////////////////////////////////////////////////////////////////////

FDataflowTextureTerminalNode::FDataflowTextureTerminalNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowTerminalNode(InParam, InGuid)
{
	RegisterInputConnection(&Image);
	RegisterInputConnection(&TextureAsset);
	RegisterOutputConnection(&Image, &Image);
}

void FDataflowTextureTerminalNode::Evaluate(UE::Dataflow::FContext& Context) const
{
	// forward values
	SafeForwardInput(Context, &Image, &Image);
}


void FDataflowTextureTerminalNode::SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const
{
	UTexture2D* AssetToSet = Cast<UTexture2D>(Asset.Get());
	if (!AssetToSet)
	{
		// use the input instead
		AssetToSet = GetValue(Context, &TextureAsset);
	}

	if (AssetToSet)
	{
		const FDataflowImage& InImage = GetValue(Context, &Image);
		if (InImage.GetWidth() > 0 && InImage.GetHeight() > 0)
		{
			DataflowTextureAssetNodes::Private::UpdateTexture2DFromImage(*AssetToSet, InImage.GetImage());
		}
	}
}
