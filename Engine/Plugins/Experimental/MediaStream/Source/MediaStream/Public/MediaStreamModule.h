// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "Logging/LogMacros.h"

enum class EMediaStreamPlaybackState : uint8;

DECLARE_LOG_CATEGORY_EXTERN(LogMediaStream, Log, All);

DECLARE_MULTICAST_DELEGATE_OneParam(FMediaStreamEditorPlaybackStateDelegate, EMediaStreamPlaybackState)

/**
 * Media Stream - Content/type agnostic chainable media proxy with media player integration.
 */
class FMediaStreamModule : public IModuleInterface
{
public:
	MEDIASTREAM_API static FMediaStreamModule& Get();

	MEDIASTREAM_API FMediaStreamEditorPlaybackStateDelegate& GetEditorPlaybackStateEvent();

	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface

private:
	FMediaStreamEditorPlaybackStateDelegate EditorPlaybackStateDelegate;
};
