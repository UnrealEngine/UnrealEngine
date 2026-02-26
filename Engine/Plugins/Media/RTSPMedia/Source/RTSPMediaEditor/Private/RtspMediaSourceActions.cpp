// Copyright Epic Games, Inc. All Rights Reserved.

#include "RtspMediaSourceActions.h"

#include "RtspMediaSource.h"

#define LOCTEXT_NAMESPACE "RtspMediaSourceActions"

bool FRtspMediaSourceActions::CanFilter()
{
	return true;
}

FText FRtspMediaSourceActions::GetName() const
{
	return LOCTEXT("RtspMediaSource_Name", "RTSP Media Source");
}

UClass* FRtspMediaSourceActions::GetSupportedClass() const
{
	return URtspMediaSource::StaticClass();
}

FColor FRtspMediaSourceActions::GetTypeColor() const
{
	return FColor(0, 180, 160);
}

#undef LOCTEXT_NAMESPACE
