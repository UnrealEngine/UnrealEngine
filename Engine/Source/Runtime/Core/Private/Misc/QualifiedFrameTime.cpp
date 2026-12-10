// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/QualifiedFrameTime.h"

FQualifiedFrameTime::FQualifiedFrameTime(const FTimecode& InTimecode, const FFrameRate& InRate)
	: Time(InTimecode.ToFrameNumber(InRate), InTimecode.Subframe)
	, Rate(InRate)
{
}

FTimecode FQualifiedFrameTime::ToTimecode() const
{
	return FTimecode::FromFrameTime(Time, Rate);
}

FTimecode FQualifiedFrameTime::ToTimecode(bool bDropFrame) const
{
	return FTimecode::FromFrameTime(Time, Rate, bDropFrame);
}
