// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/CriticalSection.h"
#include "Hash/Blake3.h"
#include "RHI.h"

#if WITH_EDITOR
#include "Materials/StringTemplate.h"
#include "Templates/SharedPointer.h"

#define UE_API MATERIALBUILD_API

/** Cache of material templates to be used for material source generation. */
struct FMaterialSourceTemplate
{
	/** Returns the singleton instance */
	UE_API static FMaterialSourceTemplate& Get();

	FMaterialSourceTemplate();

	/** Creates and returns a string template resolver for the specified shader platform.
	 * The appropriate template is loaded for the first time if it wasn't loaded before.
	 * The resolver keeps the template it was created from alive, so a reload on another thread does not affect it. */
	UE_API FStringTemplateResolver BeginResolve(EShaderPlatform ShaderPlatform, int32* MaterialTemplateLineNumber = nullptr);

	/** Returns the string template for specified shader platform. A reload publishes a new template and leaves this one as it is. */
	UE_API TSharedRef<const FStringTemplate> GetTemplate(EShaderPlatform ShaderPlatform);

	/** Returns the hash of the material template for the specified shader platform.
	  * The information hashed is the names of the named parameters contained in the template string (insensitive to ordering).
	  */
	FBlake3Hash GetTemplateHash(EShaderPlatform ShaderPlatform);

	/** Loads a material source template if still unloaded. */
	bool Preload(EShaderPlatform ShaderPlatform);

	/** A material template as loaded from file, with what is derived from it. Not modified once it is in LoadedTemplates. */
	struct FLoadedTemplate
	{
		/** The parsed template */
		FStringTemplate Template;

		/** Hash of the names of the template's named parameters, insensitive to their order */
		FBlake3Hash Hash;

		/** Line number of the '#line' statement in the template file */
		int32 LineNumber = INDEX_NONE;
	};

	/** Returns the template loaded for the specified shader platform, loading it first if needed. */
	TSharedRef<const FLoadedTemplate> GetLoadedTemplate(EShaderPlatform ShaderPlatform);

	/** Loaded templates per shader platform. Always valid; a platform that has not loaded yet holds an empty template.
	  * Replaced as a whole on reload, so that a reader holding the previous one is not affected. */
	TSharedPtr<const FLoadedTemplate> LoadedTemplates[SP_NumPlatforms];

	/** Per shader platform flags that are set true if the template is invalidated by a file change. */
	bool bFileWatchInvalidation[SP_NumPlatforms];

	/** Handle for file watcher. */
	FDelegateHandle FileWatchHandle;

	/** RW locks for thread safe access */
	FRWLock RWLocks[SP_NumPlatforms];
};

#undef UE_API

#endif // WITH_EDITOR
