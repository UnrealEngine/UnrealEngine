// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/LocalizationResourceTextSource.h"

#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "HAL/FileManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Paths.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"

bool FLocalizationResourceTextSource::GetNativeCultureName(const ELocalizedTextSourceCategory InCategory, FString& OutNativeCultureName)
{
	FString NativeCultureName = TextLocalizationResourceUtil::GetNativeCultureName(InCategory);
	if (!NativeCultureName.IsEmpty())
	{
		OutNativeCultureName = MoveTemp(NativeCultureName);
		return true;
	}
	return false;
}

void FLocalizationResourceTextSource::GetLocalizedCultureNames(const ELocalizationLoadFlags InLoadFlags, TSet<FString>& OutLocalizedCultureNames)
{
	TArray<FString> LocalizationPaths;
	if (EnumHasAnyFlags(InLoadFlags, ELocalizationLoadFlags::Editor))
	{
		LocalizationPaths += FPaths::GetEditorLocalizationPaths();
	}
	if (EnumHasAnyFlags(InLoadFlags, ELocalizationLoadFlags::Game))
	{
		LocalizationPaths += FPaths::GetGameLocalizationPaths();
	}
	if (EnumHasAnyFlags(InLoadFlags, ELocalizationLoadFlags::Engine))
	{
		LocalizationPaths += FPaths::GetEngineLocalizationPaths();
	}
	if (EnumHasAnyFlags(InLoadFlags, ELocalizationLoadFlags::Additional))
	{
		FCoreDelegates::GatherAdditionalLocResPathsCallback.Broadcast(LocalizationPaths);
	}

	TArray<FString> LocalizedCultureNames = TextLocalizationResourceUtil::GetLocalizedCultureNames(LocalizationPaths);
	OutLocalizedCultureNames.Append(MoveTemp(LocalizedCultureNames));
}

void FLocalizationResourceTextSource::LoadLocalizedResources(const ELocalizationLoadFlags InLoadFlags, TConstArrayView<FString> InPrioritizedCultures, FTextLocalizationResource& InOutNativeResource, FTextLocalizationResource& InOutLocalizedResource)
{
	// Kept so that, after the load, the registry can be told which of these actually yielded data
	TArray<FString> MountedChunkedTargetPaths;

	auto GetGameLocalizationPaths = [this, &MountedChunkedTargetPaths]()
	{
		TArray<FString> LocalizationPaths = FPaths::GetGameLocalizationPaths();

		// Project targets declare their chunks in their own primary LocMeta, same as plugin targets do, but nothing
		// else has cause to open a project target's LocMeta - so read them here, before deciding which per-chunk
		// paths to sweep. Plugin targets are registered from the LocMeta their mount already reads.
		ChunkRegistry.RegisterTargetsFromPaths(LocalizationPaths);

		// Re-sweep every per-chunk target that both LocMeta declared and a mounted chunk delivered. These are not
		// assumed to be located under the project path, so a plugin-owned localization target works as well.
		ChunkRegistry.GetMountedChunkTargetPaths(MountedChunkedTargetPaths);
		LocalizationPaths.Append(MountedChunkedTargetPaths);

		return LocalizationPaths;
	};

	// Collect the localization paths to load from.
	TArray<FString> GameNativePaths;
	TArray<FString> GameLocalizationPaths;
	if (ShouldLoadNativeGameData(InLoadFlags))
	{
		GameNativePaths += GetGameLocalizationPaths();
	}
	else if (ShouldLoadGame(InLoadFlags))
	{
		GameLocalizationPaths += GetGameLocalizationPaths();
	}

	TArray<FString> EditorNativePaths;
	TArray<FString> EditorLocalizationPaths;
	if (ShouldLoadEditor(InLoadFlags))
	{
		EditorLocalizationPaths += FPaths::GetEditorLocalizationPaths();
		EditorLocalizationPaths += FPaths::GetToolTipLocalizationPaths();

		bool bShouldUseLocalizedPropertyNames = false;
		if (!GConfig->GetBool(TEXT("Internationalization"), TEXT("ShouldUseLocalizedPropertyNames"), bShouldUseLocalizedPropertyNames, GEditorSettingsIni))
		{
			GConfig->GetBool(TEXT("Internationalization"), TEXT("ShouldUseLocalizedPropertyNames"), bShouldUseLocalizedPropertyNames, GEngineIni);
		}

		if (bShouldUseLocalizedPropertyNames)
		{
			EditorLocalizationPaths += FPaths::GetPropertyNameLocalizationPaths();
		}
		else
		{
			EditorNativePaths += FPaths::GetPropertyNameLocalizationPaths();
		}
	}

	TArray<FString> EngineLocalizationPaths;
	if (ShouldLoadEngine(InLoadFlags))
	{
		EngineLocalizationPaths += FPaths::GetEngineLocalizationPaths();
	}

	// Gather any additional paths that are unknown to the UE4 core (such as plugins)
	TArray<FString> AdditionalLocalizationPaths;
	if (ShouldLoadAdditional(InLoadFlags))
	{
		FCoreDelegates::GatherAdditionalLocResPathsCallback.Broadcast(AdditionalLocalizationPaths);
	}

	TArray<FString> PrioritizedLocalizationPaths;
	PrioritizedLocalizationPaths += GameLocalizationPaths;
	PrioritizedLocalizationPaths += EditorLocalizationPaths;
	PrioritizedLocalizationPaths += EngineLocalizationPaths;
	PrioritizedLocalizationPaths += AdditionalLocalizationPaths;

	TArray<FString> PrioritizedNativePaths;
	if (ShouldLoadNative(InLoadFlags))
	{
		PrioritizedNativePaths = PrioritizedLocalizationPaths;

		if (EditorNativePaths.Num() > 0)
		{
			for (const FString& LocalizationPath : EditorNativePaths)
			{
				PrioritizedNativePaths.AddUnique(LocalizationPath);
			}
		}
	}

	// Only request the loaded-path output when chunked targets are mounted
	const bool bHasMountedChunkedTargets = !MountedChunkedTargetPaths.IsEmpty();
	TArray<FString> LoadedLocalizationPaths;
	LoadLocalizedResourcesFromPaths(PrioritizedNativePaths, PrioritizedLocalizationPaths, GameNativePaths, InLoadFlags, InPrioritizedCultures, InOutNativeResource, InOutLocalizedResource, bHasMountedChunkedTargets ? &LoadedLocalizationPaths : nullptr);

	if (bHasMountedChunkedTargets)
	{
		// Update loaded chunks registry so the container that later reports an already-swept chunk wouldn't reload that target and mark dirty every FText.
		LoadedLocalizationPaths.RemoveAll([&MountedChunkedTargetPaths](const FString& LoadedLocalizationPath)
		{
			return !MountedChunkedTargetPaths.Contains(LoadedLocalizationPath);
		});
		ChunkRegistry.MarkChunkedTargetsLoaded(LoadedLocalizationPaths);
	}
}

UE_TRACE_EVENT_BEGIN(Cpu, LoadLocalizationResourcesForCulture, NoSync)
UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Culture)
UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Filename)
UE_TRACE_EVENT_END()

void FLocalizationResourceTextSource::LoadLocalizedResourcesFromPaths(TConstArrayView<FString> InPrioritizedNativePaths, TConstArrayView<FString> InPrioritizedLocalizationPaths, TConstArrayView<FString> InGameNativePaths, const ELocalizationLoadFlags InLoadFlags, TConstArrayView<FString> InPrioritizedCultures, FTextLocalizationResource& InOutNativeResource, FTextLocalizationResource& InOutLocalizedResource, TArray<FString>* OutLoadedLocalizationPaths) const
{
	SCOPED_BOOT_TIMING("LoadLocalizedResourcesFromPaths");

	const int32 BaseResourcePriority = GetPriority() * -1; // Flip the priority as larger text source priorities are more important, but smaller text resource priorities are more important
	const int32 NativeResourcePriority = BaseResourcePriority + InPrioritizedCultures.Num(); // Native resources always prioritize below any localized ones

	static const FString PlatformLocalizationFolderName = FPaths::GetPlatformLocalizationFolderName();
	static const FString PlatformName = ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
	auto LoadLocalizationResourcesForCulture = [](FTextLocalizationResource& InOutLocRes, const FString& InLocalizationPath, const FString& InCulture, const FString& InLocResFilename, const int32 InLocResPriority) -> bool
	{
		bool bLocResLoaded = false;

		const TArray<FString>& DisabledLocalizationTargets = TextLocalizationResourceUtil::GetDisabledLocalizationTargets();
		if (DisabledLocalizationTargets.Num() > 0)
		{
			const FString LocalizationTargetName = FPaths::GetBaseFilename(InLocResFilename);
			if (DisabledLocalizationTargets.Contains(LocalizationTargetName))
			{
				return false;
			}
		}

		{ 
			const FString PlatformAgnosticLocResFilename = InLocalizationPath / InCulture / InLocResFilename;
#if CPUPROFILERTRACE_ENABLED
			UE_TRACE_LOG_SCOPED_T(Cpu, LoadLocalizationResourcesForCulture, CpuChannel)
				<< LoadLocalizationResourcesForCulture.Culture(*InCulture)
				<< LoadLocalizationResourcesForCulture.Filename(*PlatformAgnosticLocResFilename);
#endif // CPUPROFILERTRACE_ENABLED
			bLocResLoaded |= InOutLocRes.LoadFromFile(PlatformAgnosticLocResFilename, InLocResPriority);
		}

		const FString PlatformSpecificLocResFilename = InLocalizationPath / PlatformLocalizationFolderName / PlatformName / InCulture / InLocResFilename;
		if (FPaths::FileExists(PlatformSpecificLocResFilename))
		{
#if CPUPROFILERTRACE_ENABLED
			UE_TRACE_LOG_SCOPED_T(Cpu, LoadLocalizationResourcesForCulture, CpuChannel)
				<< LoadLocalizationResourcesForCulture.Culture(*InCulture)
				<< LoadLocalizationResourcesForCulture.Filename(*PlatformSpecificLocResFilename);
#endif // CPUPROFILERTRACE_ENABLED
			bLocResLoaded |= InOutLocRes.LoadFromFile(PlatformSpecificLocResFilename, InLocResPriority);
		}

		return bLocResLoaded;
	};

	// Load the native texts first to ensure we always apply translations to a consistent base
	if (ShouldLoadNative(InLoadFlags) && InPrioritizedNativePaths.Num() > 0)
	{
		for (const FString& LocalizationPath : InPrioritizedNativePaths)
		{
			if (!IFileManager::Get().DirectoryExists(*LocalizationPath))
			{
				continue;
			}

			const FString LocMetaFilename = FPaths::GetBaseFilename(LocalizationPath) + TEXT(".locmeta");

			FTextLocalizationMetaDataResource LocMetaResource;
			if (LocMetaResource.LoadFromFile(LocalizationPath / LocMetaFilename))
			{
				// We skip loading the native text if we're transitioning to the native culture as there's no extra work that needs to be done
				if (!LocMetaResource.NativeCulture.IsEmpty() && !InPrioritizedCultures.Contains(LocMetaResource.NativeCulture))
				{
					LoadLocalizationResourcesForCulture(InOutNativeResource, LocalizationPath, LocMetaResource.NativeCulture, FPaths::GetCleanFilename(LocMetaResource.NativeLocRes), NativeResourcePriority);
				}
			}
		}
	}

	// The editor cheats and loads the games native localizations.
	if (ShouldLoadNativeGameData(InLoadFlags) && InGameNativePaths.Num() > 0)
	{
		const FString NativeGameCulture = TextLocalizationResourceUtil::GetNativeProjectCultureName();
		if (!NativeGameCulture.IsEmpty())
		{
			for (const FString& LocalizationPath : InGameNativePaths)
			{
				if (!IFileManager::Get().DirectoryExists(*LocalizationPath))
				{
					continue;
				}

				const FString LocResFilename = FPaths::GetBaseFilename(LocalizationPath) + TEXT(".locres");
				if (LoadLocalizationResourcesForCulture(InOutLocalizedResource, LocalizationPath, NativeGameCulture, LocResFilename, NativeResourcePriority) && OutLoadedLocalizationPaths)
				{
					OutLoadedLocalizationPaths->Add(LocalizationPath);
				}
			}
		}
	}

	// Read culture localization resources.
	if (InPrioritizedLocalizationPaths.Num() > 0)
	{
		TBitArray<> LoadedLocalizationPathFlags;
		if (OutLoadedLocalizationPaths)
		{
			LoadedLocalizationPathFlags.Init(false, InPrioritizedLocalizationPaths.Num());
		}

		for (int32 CultureIndex = 0; CultureIndex < InPrioritizedCultures.Num(); ++CultureIndex)
		{
			const FString& PrioritizedCultureName = InPrioritizedCultures[CultureIndex];
			for (int32 PathIndex = 0; PathIndex < InPrioritizedLocalizationPaths.Num(); ++PathIndex)
			{
				const FString& LocalizationPath = InPrioritizedLocalizationPaths[PathIndex];
				if (!IFileManager::Get().DirectoryExists(*LocalizationPath))
				{
					continue;
				}

				const FString LocResFilename = FPaths::GetBaseFilename(LocalizationPath) + TEXT(".locres");
				if (LoadLocalizationResourcesForCulture(InOutLocalizedResource, LocalizationPath, PrioritizedCultureName, LocResFilename, BaseResourcePriority + CultureIndex) && OutLoadedLocalizationPaths)
				{
					LoadedLocalizationPathFlags[PathIndex] = true;
				}
			}
		}

		if (OutLoadedLocalizationPaths)
		{
			for (TConstSetBitIterator<> It(LoadedLocalizationPathFlags); It; ++It)
			{
				OutLoadedLocalizationPaths->Add(InPrioritizedLocalizationPaths[It.GetIndex()]);
			}
		}
	}
}
