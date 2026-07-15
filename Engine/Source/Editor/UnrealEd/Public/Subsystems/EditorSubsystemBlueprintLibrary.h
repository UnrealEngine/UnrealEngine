// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SubclassOf.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "EditorSubsystem.h"

#include "EditorSubsystemBlueprintLibrary.generated.h"

UCLASS(MinimalAPI)
class UEditorSubsystemBlueprintLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	/** Get a Local Player Subsystem from the Local Player associated with the provided context */
	UFUNCTION(BlueprintPure, Category = "Editor Subsystems", meta = (BlueprintInternalUseOnly = "true"))
	static UNREALED_API UEditorSubsystem* GetEditorSubsystem(TSubclassOf<UEditorSubsystem> Class);

	// Static: fully-qualified GetOptions references (async node param) require FUNC_Static (PropertyEditorUtils).
	UFUNCTION()
	static TArray<FName> GetPreviewPlatformOptions();
	
	/**
	 * Toggle the Preview Platform. No-op with a warning while a SetPreviewPlatformAndWaitForCompletion is in flight.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor")
	static UNREALED_API void TogglePreviewPlatform();

	/**
	 * Sets the Preview Platform. No-op with a warning while a SetPreviewPlatformAndWaitForCompletion is in flight.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor")
	static UNREALED_API void SetPreviewPlatform(UPARAM(meta = (GetOptions = "GetPreviewPlatformOptions")) FName PreviewShaderPlatformName);

	/**
	 * Gets the Preview Platform Name
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor")
	static UNREALED_API FName GetPreviewPlatformName();

	/**
	 * Disable the Preview Platform. No-op with a warning while a SetPreviewPlatformAndWaitForCompletion is in flight.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor")
	static UNREALED_API void DisablePreviewPlatform();
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPreviewPlatformChanged, FName, PreviewPlatformName);

/**
 * Sets the preview platform and completes once the editor's shader and asset compilation queues have drained after the switch.
 */
UCLASS(MinimalAPI)
class USetPreviewPlatformAndWaitForCompletionAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	/**
	 * Sets the Preview Platform and completes once the shader and asset compilation queues for the change have drained.
	 * NoWorkConfirmationSeconds is how long the queues must stay empty before Completed fires; raise it if completions sneak through while work is still trickling in.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor", meta = (BlueprintInternalUseOnly = "true"))
	static UNREALED_API USetPreviewPlatformAndWaitForCompletionAction* SetPreviewPlatformAndWaitForCompletion(UPARAM(meta = (GetOptions = "/Script/UnrealEd.EditorSubsystemBlueprintLibrary.GetPreviewPlatformOptions")) FName PreviewShaderPlatformName, float NoWorkConfirmationSeconds = 0.5f);

	virtual void Activate() override;
	virtual void SetReadyToDestroy() override;

	/** Fired once the change has fully completed, with the platform name active at that moment (None when the request resolved to the editor's default platform). */
	UPROPERTY(BlueprintAssignable)
	FOnPreviewPlatformChanged Completed;

	/** Fired with the requested name when it cannot be applied: unknown entry, unregistered shader platform, another wait in flight, or no editor. */
	UPROPERTY(BlueprintAssignable)
	FOnPreviewPlatformChanged Failed;

private:
	void HandlePreviewPlatformChangeComplete();

	FName RequestedPlatformName;
	float NoWorkConfirmationSeconds = 0.5f;
	float SecondsWithoutWork = 0.f;
};
