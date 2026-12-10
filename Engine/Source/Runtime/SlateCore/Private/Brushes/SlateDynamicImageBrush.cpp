// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Brushes/SlateDynamicImageBrush.h"
#include "Application/SlateApplicationBase.h"


/* FSlateDynamicImageBrush structors
 *****************************************************************************/


TSharedPtr<FSlateDynamicImageBrush> FSlateDynamicImageBrush::CreateWithImageData(
	const FName InTextureName,
	const FVector2f& InImageSize,
	const TArray<uint8>& InImageData,
	const FLinearColor& InTint,
	ESlateBrushTileType::Type InTiling,
	ESlateBrushImageType::Type InImageType)
{
	TSharedPtr<FSlateDynamicImageBrush> Brush;
	// The application can be initialized without a renderer, in which case no resource can be generated.
	FSlateRenderer* Renderer = FSlateApplicationBase::IsInitialized() ? FSlateApplicationBase::Get().GetRenderer() : nullptr;
	if (Renderer &&
		InImageSize.X > 0.f && InImageSize.Y > 0.f &&
		Renderer->GenerateDynamicImageResource(InTextureName, (uint32)InImageSize.X, (uint32)InImageSize.Y, InImageData))
	{
		Brush = MakeShareable(new FSlateDynamicImageBrush(
			InTextureName,
			InImageSize,
			InTint,
			InTiling,
			InImageType));
	}
	return Brush;
}

void FSlateDynamicImageBrush::ReleaseResource()
{
	ReleaseResourceInternal();	
}

void FSlateDynamicImageBrush::ReleaseResourceInternal()
{
	if (bIsInitialized)
	{
		bIsInitialized = false;
		if (FSlateApplicationBase::IsInitialized())
		{
			ResourceHandle = FSlateResourceHandle();

			UObject* Object = GetResourceObject();
			// Brush resource is no longer referenced by this object
			if (Object && bRemoveResourceFromRootSet)
			{
				Object->RemoveFromRoot();
			}

			if (FSlateRenderer* Renderer = FSlateApplicationBase::Get().GetRenderer())
			{
				Renderer->ReleaseDynamicResource(*this);
			}

		}
	}
}

FSlateDynamicImageBrush::~FSlateDynamicImageBrush( )
{
	ReleaseResourceInternal();
}
