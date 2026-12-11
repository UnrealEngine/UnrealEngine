// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Materials/MaterialSourceTemplate.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "DirectoryWatcherModule.h"
#include "Hash/Blake3.h"
#include "IDirectoryWatcher.h"
#include "MaterialShared.h"
#include "Misc/ScopeRWLock.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"
#include "Templates/Function.h"

FMaterialSourceTemplate& FMaterialSourceTemplate::Get()
{
	static FMaterialSourceTemplate Instance;
	return Instance;
}

FMaterialSourceTemplate::FMaterialSourceTemplate()
{
	const TSharedRef<const FLoadedTemplate> NotLoaded = MakeShared<FLoadedTemplate>();
	for (int32 ShaderPlatformIndex = 0; ShaderPlatformIndex < SP_NumPlatforms; ++ShaderPlatformIndex)
	{
		LoadedTemplates[ShaderPlatformIndex] = NotLoaded;
		bFileWatchInvalidation[ShaderPlatformIndex] = false;
	}

	TUniqueFunction<void()> RegisterFileWatch = [this]()
	{
		FString FileWatchDirectory(FPaths::EngineDir() + TEXT("Shaders/Private"));

		FDirectoryWatcherModule& DirectoryWatcherModule = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>("DirectoryWatcher");
		DirectoryWatcherModule.Get()->RegisterDirectoryChangedCallback_Handle(
			FileWatchDirectory,
			IDirectoryWatcher::FDirectoryChanged::CreateLambda([this](const TArray<struct FFileChangeData>& Changes)
			{
				for (FFileChangeData const& Change : Changes)
				{
					if ((Change.Action == FFileChangeData::FCA_Modified || Change.Action == FFileChangeData::FCA_Added) && Change.Filename.EndsWith(TEXT("MaterialTemplate.ush")))
					{
						for (int32 ShaderPlatformIndex = 0; ShaderPlatformIndex < SP_NumPlatforms; ++ShaderPlatformIndex)
						{
							FWriteScopeLock Lock{ RWLocks[ShaderPlatformIndex] };
							// Only set invalidation flag for this shader platform if we have the template loaded.
							bFileWatchInvalidation[ShaderPlatformIndex] = !LoadedTemplates[ShaderPlatformIndex]->Template.GetTemplateString().IsEmpty();
						}
					}
				}
			}),
			FileWatchHandle);
	};

	// Module loading and directory watchers are game-thread only (the Linux watcher asserts), but the first Get() can
	// come from a worker thread, e.g. material translation or the incremental cook's parallel key calculation. A template
	// edit made before the deferred registration runs is not picked up.
	if (IsInGameThread())
	{
		RegisterFileWatch();
	}
	else
	{
		AsyncTask(ENamedThreads::GameThread, MoveTemp(RegisterFileWatch));
	}
}

FStringTemplateResolver FMaterialSourceTemplate::BeginResolve(EShaderPlatform ShaderPlatform, int32* MaterialTemplateLineNumber)
{
	TSharedRef<const FLoadedTemplate> Loaded = GetLoadedTemplate(ShaderPlatform);

	if (MaterialTemplateLineNumber)
	{
		*MaterialTemplateLineNumber = Loaded->LineNumber;
	}

	return FStringTemplateResolver(TSharedRef<const FStringTemplate>(Loaded, &Loaded->Template), 50 * 1024);
}

TSharedRef<const FStringTemplate> FMaterialSourceTemplate::GetTemplate(EShaderPlatform ShaderPlatform)
{
	TSharedRef<const FLoadedTemplate> Loaded = GetLoadedTemplate(ShaderPlatform);
	return TSharedRef<const FStringTemplate>(Loaded, &Loaded->Template);
}

FBlake3Hash FMaterialSourceTemplate::GetTemplateHash(EShaderPlatform ShaderPlatform)
{
	return GetLoadedTemplate(ShaderPlatform)->Hash;
}

TSharedRef<const FMaterialSourceTemplate::FLoadedTemplate> FMaterialSourceTemplate::GetLoadedTemplate(EShaderPlatform ShaderPlatform)
{
	Preload(ShaderPlatform);

	FReadScopeLock Lock{ RWLocks[ShaderPlatform] };
	return LoadedTemplates[ShaderPlatform].ToSharedRef();
}

bool FMaterialSourceTemplate::Preload(EShaderPlatform ShaderPlatform)
{
	// Is the material source template already loaded?
	{
		FReadScopeLock Lock{ RWLocks[ShaderPlatform] };
		if (!LoadedTemplates[ShaderPlatform]->Template.GetTemplateString().IsEmpty() && !bFileWatchInvalidation[ShaderPlatform])
		{
			return true;
		}
	}

	// Material source template not yet loaded. Acquire a write lock an try again.
	FWriteScopeLock Lock{ RWLocks[ShaderPlatform] };
	if (!LoadedTemplates[ShaderPlatform]->Template.GetTemplateString().IsEmpty() && !bFileWatchInvalidation[ShaderPlatform])
	{
		return true;
	}

	static const TCHAR* VirtualFilePath = TEXT("/Engine/Private/MaterialTemplate.ush");
	
	if (bFileWatchInvalidation[ShaderPlatform])
	{
		InvalidateShaderFileCacheEntry(VirtualFilePath, ShaderPlatform);
		bFileWatchInvalidation[ShaderPlatform] = false;
	}

	FString MaterialTemplateString;
	LoadShaderSourceFileChecked(VirtualFilePath, ShaderPlatform, MaterialTemplateString);

	// Normalize line endings -- preprocessor does this later if necessary, but that can run faster if it's already done, and doing it here
	// means it only happens once when the template gets loaded, rather than for every Material shader.
	MaterialTemplateString.ReplaceInline(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);

	// Find the string index of the '#line' statement in MaterialTemplate.usf
	const int32 LineIndex = MaterialTemplateString.Find(TEXT("#line"), ESearchCase::CaseSensitive);
	check(LineIndex != INDEX_NONE);

	// Count line endings before the '#line' statement
	int32 TemplateLineNumber = 1;
	int32 StartPosition = LineIndex + 1;
	const TCHAR* Cur = *MaterialTemplateString;
	const TCHAR* End = Cur + LineIndex;
	while (Cur != End)
	{
		if (*Cur++ == TEXT('\n'))
		{
			TemplateLineNumber++;
		}
	}

	// Built as a new object and published below: a resolver created from the previous template may still be reading it on another thread.
	TSharedRef<FLoadedTemplate> NewTemplate = MakeShared<FLoadedTemplate>();
	NewTemplate->LineNumber = TemplateLineNumber;

	// Load the material string template
	FStringTemplate::FErrorInfo ErrorInfo;
	if (!NewTemplate->Template.Load(MoveTemp(MaterialTemplateString), ErrorInfo))
	{
		UE_LOGF(LogMaterial, Error, "Error in MaterialTemplate.ush source template at line %d offset %d: %ls", ErrorInfo.Line, ErrorInfo.Offset, ErrorInfo.Message.GetData());
		return false;
	}

	// Calculate a template hash based on the parameter contained (regardless of order)
	FBlake3 TemplateHash;
	TArray<FStringView> Parameters;
	NewTemplate->Template.GetParameters(Parameters);
	Parameters.Sort();
	for (const FStringView& Param : Parameters)
	{
		TemplateHash.Update(Param.GetData(), Param.Len() * sizeof(TCHAR));
	}

	NewTemplate->Hash = TemplateHash.Finalize();

	LoadedTemplates[ShaderPlatform] = NewTemplate;

	return true;
}

#endif // WITH_EDITOR
