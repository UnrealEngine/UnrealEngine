// Copyright Epic Games, Inc. All Rights Reserved.

// Required to define INITIALIZE_A3D_API in order to call A3DSDKLoadLibraryA
#define INITIALIZE_A3D_API

#include "CADKernelEngine.h"
#if PLATFORM_DESKTOP

#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

namespace UE::CADKernel
{
	bool FTechSoftLibrary::bIsInitialized = false;

#ifdef WITH_HOOPS
	bool FTechSoftLibrary::Initialize()
	{
		if (bIsInitialized)
		{
			return true;
		}

		// #cad_import: Cover case when called in a game
		FString TechSoftDllPath = FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries/ThirdParty/TechSoft"), FPlatformProcess::GetBinariesSubdirectory());
		TechSoftDllPath = FPaths::ConvertRelativePathToFull(TechSoftDllPath);

		if (A3DSDKLoadLibraryA(TCHAR_TO_UTF8(*TechSoftDllPath)))
		{
			A3DStatus Status = A3DLicPutUnifiedLicense(HOOPS_LICENSE);

			A3DInt32 iMajorVersion = 0, iMinorVersion = 0;
			Status = A3DDllGetVersion(&iMajorVersion, &iMinorVersion);
			if (Status == A3D_SUCCESS)
			{
				Status = A3DDllInitialize(A3D_DLL_MAJORVERSION, A3D_DLL_MINORVERSION);
				if (Status == A3D_SUCCESS || Status == A3D_INITIALIZE_ALREADY_CALLED)
				{
					bIsInitialized = true;
					return true;
				}
			}
		}

		return false;
	}

	const TCHAR* FTechSoftLibrary::GetVersion()
	{
		static const FString Version = TEXT("TechSoft ") + FString::FromInt(A3D_DLL_MAJORVERSION) + TEXT(".") + FString::FromInt(A3D_DLL_MINORVERSION) + TEXT(".") + FString::FromInt(A3D_DLL_UPDATEVERSION);
		return bIsInitialized ? *Version : TEXT("TechSoft uninitialized");
	}
#else
	bool FTechSoftLibrary::Initialize()
	{
		return false;
	}

	const TCHAR* FTechSoftLibrary::GetVersion()
	{
		return TEXT("TechSoft unavailable");
	}
#endif
}
#endif