// Copyright Epic Games, Inc.All Rights Reserved.

#include "Utils/ParseTakeUtils.h"

#include "ParseTakeUtils.h"

namespace UE::CaptureManager
{

FTimecode ParseTimecode(const FString& InTimecodeString)
{
	return ::ParseTimecode(InTimecodeString);
}

FFrameRate ParseFrameRate(double InFrameRate)
{
	return ::ConvertFrameRate(InFrameRate);
}

}