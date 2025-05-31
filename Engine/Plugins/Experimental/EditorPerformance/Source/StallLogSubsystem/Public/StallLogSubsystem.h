// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"

#include "Containers/ContainersFwd.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"

#include "StallLogSubsystem.generated.h"

#define UE_API STALLLOGSUBSYSTEM_API

class FDelegateHandle;
class FSpawnTabArgs;
class FStallLogHistory;
struct FSlateBrush;
class SDockTab;
class SWidget;

/**
 * Subsystem that provides feedback on stall detection
 */
UCLASS(MinimalAPI)
class UStallLogSubsystem  : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;

private:

	UE_API TSharedRef<SDockTab> CreateStallLogTab(const FSpawnTabArgs& InArgs);
	UE_API const FSlateBrush* GetStatusBarBadgeIcon() const;
	UE_API const FSlateBrush* GetStatusBarBadgeNotificationIcon() const;

	UE_API void RegisterStallDetectedDelegates();
	UE_API void UnregisterStallDetectedDelegates();

private:

	FDelegateHandle OnStallDetectedDelegate;
	FDelegateHandle OnStallCompletedDelegate;
	TSharedPtr<FStallLogHistory, ESPMode::ThreadSafe> StallLogHistory;
	
	TSharedPtr<SWidget> StallLog;
	TWeakPtr<SDockTab> StallLogTab;
};

#undef UE_API
