// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"

#include "GridAlignmentSubsystem.generated.h"

/** Native delegate fired when the grid transform offset changes. */
DECLARE_MULTICAST_DELEGATE(FOnGridTransformOffsetChanged);

/** Dynamic delegate fired when the grid transform offset changes (Blueprint/Python bindable). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnGridTransformOffsetChangedDynamic, const FTransform&, NewGridTransformOffset);

/**
 * Per-world subsystem that stores grid alignment state (transform offset, custom alignment toggle).
 * Only created for EWorldType::Editor worlds, so asset editors (Blueprint, Static Mesh, etc.)
 * do not inherit the level editor's grid offset.
 */
UCLASS(MinimalAPI)
class UGridAlignmentSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:

	/**
	 * Get the current grid transform offset. Returns identity when no offset is set.
	 * Computed on-the-fly: returns the custom offset if enabled, else the contextual offset, else identity.
	 */
	UFUNCTION(BlueprintPure, Category = "Editor|Grid")
	UNREALED_API FTransform GetGridTransformOffset() const;

	/** Returns true if a grid transform offset is currently active (custom or contextual). */
	UFUNCTION(BlueprintPure, Category = "Editor|Grid")
	UNREALED_API bool HasGridTransformOffset() const;

	/** Reset the custom grid transform offset and disable custom alignment. Contextual offset is preserved. */
	UFUNCTION(BlueprintCallable, Category = "Editor|Grid")
	UNREALED_API void ResetGridTransformOffset();

	/**
	 * Set a contextual grid transform offset (e.g. from a level instance actor transform).
	 * This serves as the baseline offset when no custom alignment is enabled.
	 * Translation + rotation only, scale is ignored.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor|Grid")
	UNREALED_API void SetContextualGridTransformOffset(const FTransform& InTransform);

	/** Clear the contextual grid transform offset. */
	UFUNCTION(BlueprintCallable, Category = "Editor|Grid")
	UNREALED_API void ClearContextualGridTransformOffset();

	/** Returns true if the grid align tool is actively enabled by the user. */
	UFUNCTION(BlueprintPure, Category = "Editor|Grid")
	UNREALED_API bool IsGridAlignEnabled() const;

	/**
	 * Enable or disable the custom grid alignment without changing the stored custom transform.
	 * When disabling, the grid reverts to the contextual offset (or identity). When re-enabling,
	 * the stored custom transform is restored.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor|Grid")
	UNREALED_API void SetGridAlignEnabled(bool bEnabled);

	/**
	 * Set a custom grid transform and enable custom grid alignment.
	 * The transform is stored separately so it can survive enable/disable toggles.
	 * Translation + rotation only, scale is ignored.
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor|Grid")
	UNREALED_API void SetCustomGridTransformOffset(const FTransform& InTransform);

	/**
	 * Get the stored custom grid transform offset. This returns the user's custom
	 * transform even when grid alignment is disabled. Returns identity if not set.
	 */
	UFUNCTION(BlueprintPure, Category = "Editor|Grid")
	UNREALED_API FTransform GetCustomGridTransformOffset() const;

	/** Align selected actors' up vectors to the grid's up vector. Wraps in a scoped transaction. */
	UFUNCTION(BlueprintCallable, Category = "Editor|Grid")
	UNREALED_API void AlignSelectedActorsUpVectorToGrid();

	/** Align selected actors' full rotation to the grid rotation. Wraps in a scoped transaction. */
	UFUNCTION(BlueprintCallable, Category = "Editor|Grid")
	UNREALED_API void AlignSelectedActorsRotationToGrid();

	/** Get the subsystem for the given world context. Returns nullptr if the world has no subsystem. */
	UFUNCTION(BlueprintPure, Category = "Editor|Grid", meta = (WorldContext = "WorldContextObject"))
	static UNREALED_API UGridAlignmentSubsystem* Get(const UObject* WorldContextObject);

	/** Get the grid transform offset for a given world. Returns empty optional if no offset is active. */
	static UNREALED_API TOptional<FTransform> GetGridTransformOffsetForWorld(UWorld* InWorld);

	/** Returns the native delegate that fires when the grid transform offset changes. */
	FOnGridTransformOffsetChanged& OnGridTransformOffsetChanged() { return GridTransformOffsetChangedDelegate; }

	/** Dynamic delegate broadcast when the grid transform offset changes. Bindable in Blueprint and Python. */
	UPROPERTY(BlueprintAssignable, Category = "Editor|Grid")
	FOnGridTransformOffsetChangedDynamic OnGridTransformOffsetChangedDynamic;

protected:

	//~ UWorldSubsystem interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:

	/** Broadcast delegate changes and redraw viewports. */
	void BroadcastGridChanged();

	/** Contextual grid transform offset (e.g. level instance actor transform). Empty when not in a contextual editing mode. */
	TOptional<FTransform> ContextualGridTransformOffset;

	/** The user's custom grid transform, preserved across enable/disable toggles. */
	TOptional<FTransform> CustomGridTransformOffset;

	/** Whether the user has explicitly enabled custom grid alignment. */
	bool bCustomGridAlignEnabled = false;

	/** Delegate broadcast when the grid transform offset changes. */
	FOnGridTransformOffsetChanged GridTransformOffsetChangedDelegate;
};
