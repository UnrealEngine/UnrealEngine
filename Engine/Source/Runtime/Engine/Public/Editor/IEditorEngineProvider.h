// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/UnrealString.h"

#if WITH_EDITOR

class UWorld;
class AActor;
struct FWorldContext;

// Editor-side UEditorEngine/GEditor operations callable from the runtime Engine module
// (the PIE setup path in UGameInstance plus the VR-preview check in FAudioDevice). Presence of
// the editor engine is exposed as IsEditorEnginePresent().
class IEditorEngineProvider
{
public:
	virtual ~IEditorEngineProvider() = default;

	/** Whether GEditor (the editor engine) is present. Replaces bare `if (GEditor)` presence checks. */
	virtual bool IsEditorEnginePresent() const = 0;

	/** GEditor->CreatePIEWorldFromEntry(WorldContext, InWorld, PlayWorldMapName). */
	virtual UWorld* CreatePIEWorldFromEntry(FWorldContext& WorldContext, UWorld* InWorld, FString& PlayWorldMapName) = 0;

	/** GEditor->SpawnPlayFromHereStart(World, OutPlayerStartPIE) (2-arg overload). */
	virtual bool SpawnPlayFromHereStart(UWorld* World, AActor*& OutPlayerStartPIE) = 0;

	/** WorldContext.AddRef(static_cast<UWorld*&>(GEditor->PlayWorld)) -- ties the context to the editor's PlayWorld field. */
	virtual void TiePlayWorldToEditorContext(FWorldContext& WorldContext) = 0;

	/** GEditor->UserEditedPlayWorldURL. */
	virtual FString GetUserEditedPlayWorldURL() const = 0;

	/** GEditor->BuildPlayWorldURL(MapName, bSpectatorMode, AdditionalURLOptions). */
	virtual FString BuildPlayWorldURL(const TCHAR* MapName, bool bSpectatorMode, const FString& AdditionalURLOptions) = 0;

	/** GEditor->IsVRPreviewActive(). */
	virtual bool IsVRPreviewActive() const = 0;

	/** Live GEditor->bIsSimulatingInEditor. */
	virtual bool IsSimulatingInEditor() const = 0;

	/** Live GEditor->PlayWorld. */
	virtual UWorld* GetEditorPlayWorld() const = 0;

	/** Live GEditor->IsPlayingSessionInEditor(). */
	virtual bool IsPlayingSessionInEditor() const = 0;

	/** Live GEditor->IsPlaySessionInProgress(). */
	virtual bool IsPlaySessionInProgress() const = 0;

	/** Live GEditor->IsSimulateInEditorInProgress(). */
	virtual bool IsSimulateInEditorInProgress() const = 0;

	/** True when there is no pending play-session request, or its destination is InProcess (PIE in the same process). */
	virtual bool IsPlaySessionDestinationInProcess() const = 0;
};

ENGINE_API void SetEditorEngineProvider(IEditorEngineProvider* InProvider);
ENGINE_API IEditorEngineProvider* GetEditorEngineProvider();

#endif // WITH_EDITOR
