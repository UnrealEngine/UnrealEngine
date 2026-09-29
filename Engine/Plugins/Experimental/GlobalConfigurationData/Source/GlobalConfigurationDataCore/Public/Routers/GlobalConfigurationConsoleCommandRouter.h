// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "GlobalConfigurationRouter.h"

#if !UE_BUILD_SHIPPING
/**
 * Data router that uses console commands to register data with the system:
 * GCD.RegisterValue Name "Value" OR GCD.RegisterValue Name.Field "Value"
 * GCD.UnregisterValue Name OR GCD.UnregisterValue Name.Field
 */
class FGlobalConfigurationConsoleCommandRouter : public IGlobalConfigurationRouter
{
public:
	FGlobalConfigurationConsoleCommandRouter();

	GLOBALCONFIGURATIONDATACORE_API static bool RegisterValue(const FString& EntryName, const FStringView& Value);
	GLOBALCONFIGURATIONDATACORE_API static void UnregisterValue(const FString& EntryName);

	virtual TSharedPtr<FJsonValue> TryGetDataFromRouter(const FString& EntryName) const override;
	virtual void GetAllDataFromRouter(TMap<FString, TSharedRef<FJsonValue>>& DataOut) const override;
};
#endif // !UE_BUILD_SHIPPING
