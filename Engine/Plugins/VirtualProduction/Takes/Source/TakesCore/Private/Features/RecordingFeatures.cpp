// Copyright Epic Games, Inc. All Rights Reserved.

#include "Features/RecordingFeatures.h"
#include "Features/IModularFeatures.h"

namespace UE::RecordFeatures
{

namespace Private
{

static const FName NameRecorderFeature = TEXT("TakeRecorderRecorderFeature");

} // namespace Private

bool FRecordingFeatures::IsRecorderFeatureAvailable()
{
	return IModularFeatures::Get().IsModularFeatureAvailable(Private::NameRecorderFeature);
}

IRecorderFeature* FRecordingFeatures::GetRecorderFeature()
{
	return IsRecorderFeatureAvailable()
		? &IModularFeatures::Get().GetModularFeature<IRecorderFeature>(Private::NameRecorderFeature)
		: nullptr;
}

} // namespace UE::RecordFeatures
