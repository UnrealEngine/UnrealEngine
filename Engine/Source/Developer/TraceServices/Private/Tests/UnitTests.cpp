// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"

namespace UE::Insights::Automation
{

FString GetTraceServicesUnitTestBaseName()
{
	return FString(TEXT("UnrealInsights.UnitTest.TraceServices."));
}

} // namespace UE::Insights::Automation
