// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WasmTargetDevice.h"
#include "Interfaces/ITargetPlatform.h"



/* ITargetDevice interface
 *****************************************************************************/

bool FWasmTargetDevice::Connect( )
{
	return false;
}

void FWasmTargetDevice::Disconnect( )
{
}

FTargetDeviceId FWasmTargetDevice::GetId( ) const
{
	return FTargetDeviceId(TargetPlatformControls.PlatformName(), Path);
}


FString FWasmTargetDevice::GetName( ) const
{
	return Name;
}


FString FWasmTargetDevice::GetOperatingSystemName( )
{
	return TEXT("Wasm Browser");
}


int32 FWasmTargetDevice::GetProcessSnapshot( TArray<FTargetDeviceProcessInfo>& OutProcessInfos ) 
{
	return OutProcessInfos.Num();
}


bool FWasmTargetDevice::PowerOff( bool Force )
{
	return false;
}


bool FWasmTargetDevice::PowerOn( )
{
	return false;
}



bool FWasmTargetDevice::Reboot( bool bReconnect )
{
	return false;
}


bool FWasmTargetDevice::SupportsFeature( ETargetDeviceFeatures Feature ) const
{
	switch (Feature)
	{
	case ETargetDeviceFeatures::MultiLaunch:
		return true;

	default:
		return false;
	}
}


void FWasmTargetDevice::SetUserCredentials( const FString& UserName, const FString& UserPassword )
{
}

bool FWasmTargetDevice::GetUserCredentials( FString& OutUserName, FString& OutUserPassword )
{
	return false;
}

bool FWasmTargetDevice::TerminateProcess( const int64 ProcessId )
{
	return false;
}
