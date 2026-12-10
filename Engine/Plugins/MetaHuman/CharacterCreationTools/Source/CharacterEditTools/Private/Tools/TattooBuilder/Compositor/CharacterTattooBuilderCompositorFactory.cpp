// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"

#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderCompositor, Log, All);

TSharedRef<ICharacterTattooBuilderCompositor> MakeTattooBuilderCompositor(ECharacterTattooBuilderBackend InBackend, TSharedPtr<const ICharacterTattooBuilderArtworkReader> InArtworkReader)
{
	ECharacterTattooBuilderBackend Backend = InBackend;

#if !WITH_EDITORONLY_DATA
	// Runtime (Game, cooked): the CPU compositor reads artwork from Texture->Source, which only exists with editor-only data, so the
	// GPU compositor is the only backend that can composite here. A CPU request with the default reader runs on the GPU instead.
	if (Backend == ECharacterTattooBuilderBackend::CPU && !InArtworkReader && FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		UE_LOGF(LogCharacterTattooBuilderCompositor, Log, "Tattoo builder: the CPU compositor needs editor source data; using the GPU compositor in this build.");
		Backend = ECharacterTattooBuilderBackend::GPU;
	}
#endif
	if (Backend != ECharacterTattooBuilderBackend::CPU)
	{
		if (FCharacterTattooBuilderGPUCompositor::IsAvailable())
		{
			return MakeShared<FCharacterTattooBuilderGPUCompositor>();
		}
#if WITH_EDITORONLY_DATA
		// Null RHI (commandlets, -nullrhi tests) or no SM5 compute: the reference backend keeps the maps correct (editor only).
		UE_LOGF(LogCharacterTattooBuilderCompositor, Log, "Tattoo builder: the GPU compositor is not available on this RHI; using the CPU compositor.");
#else
		UE_LOGF(LogCharacterTattooBuilderCompositor, Warning, "Tattoo builder: the GPU compositor is not available on this RHI, and the CPU compositor needs editor source data; tattoo maps stay empty in this build.");
#endif
	}
	return MakeShared<FCharacterTattooBuilderCPUCompositor>(InArtworkReader);
}
