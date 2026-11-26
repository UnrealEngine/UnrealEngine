// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/ZenCookOnTheFlyRegisterServiceMessage.h"

#include "HAL/PlatformProcess.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Misc/StringBuilder.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ZenCookOnTheFlyRegisterServiceMessage)

FString FZenCookOnTheFlyRegisterServiceMessage::GenerateServiceId()
{
	TStringBuilder<256> ServiceIdString;
	ServiceIdString.Append(FPlatformProcess::UserName());
	ServiceIdString.Append("@");
	ServiceIdString.Append(FPlatformProcess::ComputerName());
	ServiceIdString.Append(":");
	FPathViews::ToAbsolutePath(FPaths::GetProjectFilePath(), ServiceIdString);
	return FMD5::HashBytes((unsigned char*)*ServiceIdString, ServiceIdString.Len() * sizeof(TCHAR));
}
