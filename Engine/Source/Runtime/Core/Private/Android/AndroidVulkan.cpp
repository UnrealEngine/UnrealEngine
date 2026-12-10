// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Android/AndroidVulkan.h"
#include "AndroidVulkanPrivate.h"

#include "Android/AndroidPlatformMisc.h"
#include "Logging/LogMacros.h"
#include "Misc/CString.h"

#include <dlfcn.h>

namespace UE
{
	namespace AndroidVulkan
	{
		namespace
		{
			ANSICHAR GLoaderLibrary[PathBufferSize] = "libvulkan.so";
			ANSICHAR GLoaderLibraryCandidate[PathBufferSize] = {};
			void* GLoaderLibraryCandidateHandle = nullptr;
			void* GRetainedLoaderLibraryHandle = nullptr;
			bool GLoaderLibraryLocked = false;
		}

		TMulticastDelegate<void()>& GetPreInitDelegate()
		{
			static TMulticastDelegate<void()> Delegate;
			return Delegate;
		}

		const ANSICHAR* GetLoaderLibrary()
		{
			return GLoaderLibrary;
		}

		bool CanBeUsedWithExternalProcesses()
		{
			return GRetainedLoaderLibraryHandle == nullptr;
		}

		bool RegisterLoaderLibraryCandidate(const ANSICHAR* Path, void* LoaderHandle)
		{
			if (GLoaderLibraryLocked)
			{
				UE_LOGF(LogAndroid, Warning, "Vulkan loader candidate: '%hs' registered after the Vulkan support probe, ignored", Path != nullptr ? Path : "(null)");
				return false;
			}
			if (Path == nullptr || Path[0] == '\0' || LoaderHandle == nullptr || FCStringAnsi::Strlen(Path) >= UE_ARRAY_COUNT(GLoaderLibraryCandidate))
			{
				UE_LOGF(LogAndroid, Warning, "Vulkan loader candidate: invalid registration");
				return false;
			}
			if (GLoaderLibraryCandidateHandle != nullptr)
			{
				UE_LOGF(LogAndroid, Warning, "Vulkan loader candidate: '%hs' already registered", GLoaderLibraryCandidate);
				return false;
			}
			FCStringAnsi::Strncpy(GLoaderLibraryCandidate, Path, UE_ARRAY_COUNT(GLoaderLibraryCandidate));
			GLoaderLibraryCandidateHandle = LoaderHandle;
			UE_LOGF(LogAndroid, Display, "Vulkan loader candidate: '%hs'", GLoaderLibraryCandidate);
			return true;
		}

		const ANSICHAR* GetLoaderLibraryCandidate()
		{
			return GLoaderLibraryCandidateHandle != nullptr ? GLoaderLibraryCandidate : nullptr;
		}

		void* GetLoaderLibraryCandidateHandle()
		{
			return GLoaderLibraryCandidateHandle;
		}

		void CommitLoaderLibraryCandidate()
		{
			check(GLoaderLibraryCandidateHandle != nullptr);
			check(GRetainedLoaderLibraryHandle == nullptr);
			FCStringAnsi::Strncpy(GLoaderLibrary, GLoaderLibraryCandidate, UE_ARRAY_COUNT(GLoaderLibrary));
			GRetainedLoaderLibraryHandle = GLoaderLibraryCandidateHandle;
			GLoaderLibraryCandidateHandle = nullptr;
			GLoaderLibraryCandidate[0] = '\0';
			UE_LOGF(LogAndroid, Display, "Vulkan loader library: '%hs'", GLoaderLibrary);
		}

		void RejectLoaderLibraryCandidate()
		{
			if (GLoaderLibraryCandidateHandle != nullptr)
			{
				dlclose(GLoaderLibraryCandidateHandle);
				GLoaderLibraryCandidateHandle = nullptr;
				GLoaderLibraryCandidate[0] = '\0';
			}
		}

		void LockLoaderLibrary()
		{
			GLoaderLibraryLocked = true;
		}
	}
}
