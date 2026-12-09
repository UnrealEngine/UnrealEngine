// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WasmSocketSubsystem.h"
#include "SocketSubsystemModule.h"
#include "Modules/ModuleManager.h"


/* Static initialization
*****************************************************************************/

FWasmSocketSubsystem* FWasmSocketSubsystem::SocketSingleton = NULL;

/* FSocketBSD implementation
*****************************************************************************/

bool FWasmSocket::SetNonBlocking(bool bIsNonBlocking)
{
	ensureMsgf(bIsNonBlocking, TEXT("Can't have blocking sockets on Wasm"));
    return true;
}

FName CreateSocketSubsystem( FSocketSubsystemModule& SocketSubsystemModule )
{
	FName SubsystemName(TEXT("Wasm"));
	// Create and register our singleton factor with the main online subsystem for easy access
	FWasmSocketSubsystem* SocketSubsystem = FWasmSocketSubsystem::Create();
	FString Error;
	if (SocketSubsystem->Init(Error))
	{
		SocketSubsystemModule.RegisterSocketSubsystem(SubsystemName, SocketSubsystem);
		return SubsystemName;
	}
	else
	{
		FWasmSocketSubsystem::Destroy();
		return NAME_None;
	}

}

void DestroySocketSubsystem( FSocketSubsystemModule& SocketSubsystemModule )
{
	SocketSubsystemModule.UnregisterSocketSubsystem(FName(TEXT("Wasm")));
	FWasmSocketSubsystem::Destroy();
}

/** 
 * Singleton interface for the Android socket subsystem
 * @return the only instance of the Android socket subsystem
 */
FWasmSocketSubsystem* FWasmSocketSubsystem::Create()
{
	if (SocketSingleton == NULL)
	{
		SocketSingleton = new FWasmSocketSubsystem();
	}

	return SocketSingleton;
}

/** 
 * Destroy the singleton Android socket subsystem
 */
void FWasmSocketSubsystem::Destroy()
{
	if (SocketSingleton != NULL)
	{
		SocketSingleton->Shutdown();
		delete SocketSingleton;
		SocketSingleton = NULL;
	}
}


bool FWasmSocketSubsystem::Init(FString& Error)
{
	return true;
}

/**
 * Performs Wasm specific socket clean up
 */
void FWasmSocketSubsystem::Shutdown(void)
{
}


/**
 * @return Whether the device has a properly configured network device or not
 */
bool FWasmSocketSubsystem::HasNetworkDevice()
{
	return true;
}


/**
 * Create FWasmSocket as a FSocketBSD object
 */
class FSocketBSD* FWasmSocketSubsystem::InternalBSDSocketFactory(SOCKET Socket, ESocketType SocketType, const FString& SocketDescription, const FName& SocketProtocol)
{
	// return a new socket object
	return new FWasmSocket(Socket, SocketType, SocketDescription, SocketProtocol, this);
}

/**
 * Translates an ESocketAddressInfoFlags into a value usable by getaddrinfo
 */
int32 FWasmSocketSubsystem::GetAddressInfoHintFlag(EAddressInfoFlags InFlags) const
{
	// As of writing, emscripten does not support AI_ADDRCONFIG. It is marked as an usable flag,
	// however if it is set, GAI will fail out with a bad name flag.
	// As such, remove the flag from any potential queries.
	EAddressInfoFlags ModifiedInFlags = (InFlags & ~EAddressInfoFlags::OnlyUsableAddresses);
	return FSocketSubsystemBSD::GetAddressInfoHintFlag(ModifiedInFlags);
}
