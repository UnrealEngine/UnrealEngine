// Copyright Epic Games, Inc. All Rights Reserved.

#include "Common/TargetPlatformSharedSettings.h"

#if WITH_ENGINE

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Misc/ConfigCacheIni.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Sound/AudioFormatSettings.h"
#include "StaticMeshResources.h"
#include "Templates/Invoke.h"
#include "Templates/UniquePtr.h"

namespace UE::TargetPlatform
{

namespace Private
{
	// Entries are never removed. Callers hold the returned reference for the lifetime of the
	// process, and the cache is bounded by the number of ini platforms.
	template <typename SettingsType, typename FactoryType>
	const SettingsType& GetOrCreateShared(
		TMap<FName, TUniquePtr<SettingsType>>& Cache,
		UE::FMutex& Mutex,
		FName IniPlatformName,
		FactoryType&& Factory)
	{
		UE::TUniqueLock Lock(Mutex);

		TUniquePtr<SettingsType>& Entry = Cache.FindOrAdd(IniPlatformName);
		if (!Entry.IsValid())
		{
			Entry = Invoke(Factory, IniPlatformName);
		}

		return *Entry;
	}
}

const FStaticMeshLODSettings& GetSharedStaticMeshLODSettings(FName IniPlatformName)
{
	static UE::FMutex Mutex;
	static TMap<FName, TUniquePtr<FStaticMeshLODSettings>> Cache;

	return Private::GetOrCreateShared(Cache, Mutex, IniPlatformName, [](FName PlatformName)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::TargetPlatform::CreateSharedStaticMeshLODSettings);

		TUniquePtr<FStaticMeshLODSettings> Settings = MakeUnique<FStaticMeshLODSettings>();
		Settings->Initialize(FConfigCacheIni::ForPlatform(PlatformName));
		return Settings;
	});
}

const Audio::FAudioFormatSettings& GetSharedAudioFormatSettings(FName IniPlatformName)
{
	static UE::FMutex Mutex;
	static TMap<FName, TUniquePtr<Audio::FAudioFormatSettings>> Cache;

	return Private::GetOrCreateShared(Cache, Mutex, IniPlatformName, [](FName PlatformName)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::TargetPlatform::CreateSharedAudioFormatSettings);

		return MakeUnique<Audio::FAudioFormatSettings>(
			FConfigCacheIni::ForPlatform(PlatformName), GEngineIni, PlatformName.ToString());
	});
}

}

#endif // WITH_ENGINE
