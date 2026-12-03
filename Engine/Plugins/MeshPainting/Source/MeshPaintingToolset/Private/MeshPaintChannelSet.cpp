// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintChannelSet.h"

#include "Kismet/KismetSystemLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPaintChannelSet)

FMeshPaintChannelDesc const* UMeshPaintChannelSet::GetChannelDesc(FName InChannelName) const
{
	for (FMeshPaintChannelDesc const& Channel : Channels)
	{
		if (InChannelName == Channel.ChannelName)
		{
			return &Channel;
		}
	}

	return nullptr;
}

FMeshPaintWorldChannelTarget UMeshPaintChannelSet::GetWorldChannelTarget(FName ChannelName) const
{
	FMeshPaintWorldChannelTarget Target;
	FMeshPaintChannelDesc const* Desc = GetChannelDesc(ChannelName);
	if (Desc == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("the channel set %s has no channel %s."), *GetName(), *ChannelName.ToString()));
		return Target;
	}
	Target.Texture = Desc->PaintTexture;
	Target.UVToWorldScale = Desc->UVToWorldScale;
	Target.WorldToUVBias = Desc->WorldToUVBias;
	Target.ClampUVMin = Desc->ClampUVMin;
	Target.ClampUVMax = Desc->ClampUVMax;
	Target.bWriteRed = Desc->bWriteRed;
	Target.bWriteGreen = Desc->bWriteGreen;
	Target.bWriteBlue = Desc->bWriteBlue;
	Target.bWriteAlpha = Desc->bWriteAlpha;
	return Target;
}
