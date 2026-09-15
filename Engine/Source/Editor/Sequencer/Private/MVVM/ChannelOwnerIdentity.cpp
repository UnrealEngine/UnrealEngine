// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVM/Selection/ChannelOwnerIdentity.h"
#include "CurveModel.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "Templates/TypeHash.h"

namespace UE::Sequencer
{

FChannelOwnerIdentity FChannelOwnerIdentity::FromChannel(const FChannelModel& InChannel)
{
	return FChannelOwnerIdentity(InChannel.GetSection(), InChannel.GetChannelName());
}

FChannelOwnerIdentity FChannelOwnerIdentity::FromCurve(const FCurveModel& InCurve)
{
	return FChannelOwnerIdentity(InCurve.GetOwningObject(), InCurve.GetChannelName());
}

FChannelOwnerIdentity::FChannelOwnerIdentity(UObject* const InOwner, const FName InChannelName)
	: WeakOwner(InOwner), ChannelName(InChannelName)
{
}

bool FChannelOwnerIdentity::operator==(const FChannelOwnerIdentity& InOther) const
{
	return WeakOwner == InOther.WeakOwner && ChannelName == InOther.ChannelName;
}

uint32 GetTypeHash(const FChannelOwnerIdentity& InIdentity)
{
	return HashCombine(GetTypeHash(InIdentity.WeakOwner), GetTypeHash(InIdentity.ChannelName));
}

} // namespace UE::Sequencer
