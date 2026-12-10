// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UPackage;
class USoundWave;
class USoundCue;
class UDialogueWave;
class USoundNode;
struct FDialogueContextMapping;

/**
 * Narrow interface that lets editor code use AudioEditor operations without taking a hard
 * dependency on the AudioEditor module (which depends back on UnrealEd, forming a cycle).
 * The AudioEditor module registers an implementation on startup via SetAudioEditorProvider.
 */
class IAudioEditorProvider
{
public:
	virtual ~IAudioEditorProvider() = default;

	/** Imports a sound wave from the given package. */
	virtual USoundWave* ImportSoundWave(UPackage* SoundWavePackage, const FString& InSoundWaveAssetName, const FString& InWavFilename) = 0;

	/** Replaces sound cue nodes in the graph. */
	virtual void ReplaceSoundNodesInGraph(USoundCue* SoundCue, UDialogueWave* DialogueWave, TArray<USoundNode*>& NodesToReplace, const FDialogueContextMapping& ContextMapping) = 0;

	/** Returns the AudioEditor "use submixes for preview sound" setting. */
	virtual bool ShouldUseSubmixesForPreviewSound() = 0;
};

/** Registers (or clears, with nullptr) the active audio editor provider. Called by the AudioEditor module. */
EDITORFRAMEWORK_API void SetAudioEditorProvider(IAudioEditorProvider* InProvider);

/** Returns the registered audio editor provider, or nullptr if the AudioEditor module is not loaded. */
EDITORFRAMEWORK_API IAudioEditorProvider* GetAudioEditorProvider();
