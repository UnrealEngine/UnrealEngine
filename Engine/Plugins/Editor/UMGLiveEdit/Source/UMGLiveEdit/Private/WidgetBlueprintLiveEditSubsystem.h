// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorSubsystem.h"
#include "Templates/UniquePtr.h"

#include "WidgetBlueprintLiveEditSubsystem.generated.h"

class FWidgetBlueprintLiveEditReinstancer;
class FWidgetBlueprintLiveEditSync;
class UUserWidget;
class UWidgetBlueprint;

/**
 * Applies widget blueprint edits to the running PIE widget instances while UMG.Editor.LiveEditInPIE is on.
 * Listens only while the switch is on and PIE runs; the sync and the reinstancer do the per-edit work.
 */
UCLASS()
class UWidgetBlueprintLiveEditSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UWidgetBlueprintLiveEditSubsystem();
	virtual ~UWidgetBlueprintLiveEditSubsystem() override;

	//~ Begin USubsystem Interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem Interface

	/** Returns true when edits to WidgetBlueprint apply to its running PIE instances. */
	UFUNCTION(BlueprintCallable, Category = "UMG Live Edit")
	bool IsLiveEditActive(const UWidgetBlueprint* WidgetBlueprint) const;

	/** Returns the PIE instances of WidgetBlueprint's generated class and of classes derived from it. */
	UFUNCTION(BlueprintCallable, Category = "UMG Live Edit")
	TArray<UUserWidget*> GetLiveInstances(const UWidgetBlueprint* WidgetBlueprint) const;

	/** Returns true for a user widget that runs in a PIE world (not a template or design-time preview). */
	static bool IsLiveInstance(const UUserWidget& UserWidget);

	/** Returns true while the sync and the reinstancer listen for edits. */
	bool IsListening() const;

	/** Starts or stops listening to match the switch and the PIE state. */
	void UpdateListening();

	/** PIE lifecycle handlers, bound to UE::Editor::PIE::OnBegin and OnEnd. */
	void HandlePIEStarted(bool bIsSimulating);
	void HandlePIEEnded(bool bIsSimulating);

private:
	TUniquePtr<FWidgetBlueprintLiveEditSync> Sync;
	TUniquePtr<FWidgetBlueprintLiveEditReinstancer> Reinstancer;

	/** True between PIE start and PIE end. */
	bool bIsPIERunning = false;
};
