// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rendering/RenderingCommon.h"
#include "Input/NavigationReply.h"
#include "PixelFormat.h"

EPixelFormat ISlateViewport::GetSceneTargetFormat() const
{
	return EPixelFormat::PF_Unknown;
}

FNavigationReply ISlateViewport::OnNavigation( const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent )
{
	return FNavigationReply::Stop();
}
