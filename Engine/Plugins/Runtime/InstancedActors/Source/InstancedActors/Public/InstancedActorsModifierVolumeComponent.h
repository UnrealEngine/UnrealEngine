// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InstancedActorsTypes.h"
#include "Misc/NotNull.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/BitArray.h"
#include "InstancedActorsModifierVolumeComponent.generated.h"


class AInstancedActorsManager;
class UInstancedActorsModifierBase;
class UInstancedActorsSubsystem;
struct FInstancedActorsIterationContext;

UENUM(BlueprintType)
enum class EInstancedActorsVolumeShape : uint8
{
	Box,
	Sphere
};

/**
 * A 3D volume component with a list of Modifiers to execute against any Instanced Actor's found within the volume.
 * @see UInstancedActorsModifierBase
 */
UCLASS(MinimalAPI, ClassGroup="Instanced Actors", HideCategories=(Object, HLOD, Lighting, VirtualTexture, Collision, TextureStreaming, Mobile, Physics, Tags, AssetUserData, Activation, Cooking, Navigation, Input, Mobility), Meta=(BlueprintSpawnableComponent))
class UInstancedActorsModifierVolumeComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:

	INSTANCEDACTORS_API UInstancedActorsModifierVolumeComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	// Volume bounds shape
	// Note: Replicated only in the initial bunch
	UPROPERTY(Replicated, EditAnywhere, Category="Instanced Actor Modifier Volume")
	EInstancedActorsVolumeShape Shape = EInstancedActorsVolumeShape::Box;

	// Local space volume half-extent (size along side = Extent * 2 * ComponentScale3D). Used if Shape == Box
	// Note: Replicated only in the initial bunch
	UPROPERTY(Replicated, EditAnywhere, Category="Instanced Actor Modifier Volume", meta=(EditCondition="Shape==EInstancedActorsVolumeShape::Box", EditConditionHides))
	FVector Extent = FVector(1.0f);

	// Local space volume radius (diameter = Radius * 2 * ComponentScale3D). Used if Shape == Sphere
	// Note: Replicated only in the initial bunch
	UPROPERTY(Replicated, EditAnywhere, Category="Instanced Actor Modifier Volume", meta=(EditCondition="Shape==EInstancedActorsVolumeShape::Sphere", EditConditionHides))
	float Radius = 1.0f;

	UPROPERTY(EditAnywhere, Category="Instanced Actor Modifier Volume", Instanced)
	TArray<TObjectPtr<UInstancedActorsModifierBase>> Modifiers;

	/** 
	 * If true, instances within the same outer level as this modifier volume will be skipped for modification.
	 * Useful when placed in injected or streaming levels, to modify the root level they're place in e.g: to clear 
	 * space for the injected level.
	 */
	UPROPERTY(EditAnywhere, Category="Instanced Actor Modifier Volume")
	bool bIgnoreOwnLevelsInstances = false;

	/**
	* If set, instances in IAMs which belong to these levels will be skipped (unaffected) by this modifier volume. 
	* Useful for putting a modifier volume in a sub-level to affect the outer level it's placed in, but  
	* skipping the sub-level content.
	*/
	UPROPERTY(Replicated, EditAnywhere, AdvancedDisplay, Category="Instanced Actor Modifier Volume")
	TArray<TSoftObjectPtr<UWorld>> LevelsToIgnore;

	UPROPERTY(EditAnywhere, Category="Rendering")
	FColor Color = FColor::White;

	UPROPERTY(EditAnywhere, Category="Rendering")
	bool bDrawOnlyIfSelected = false;

	UPROPERTY(EditAnywhere, Category="Rendering")
	float LineThickness = 5.0f;

	/**
	 * Registers with Subsystem unless already registered with that same subsystem; a different initialized subsystem replaces the
	 * registration. Requires registered component bounds: a volume whose BeginPlay has not run is skipped and registers itself in BeginPlay.
	 * An uninitialized or deinitialized subsystem, or one of another world, is refused with a Warning. Game thread only.
	 * @return true when registered with Subsystem on return, whether by this call or before it.
	 */
	INSTANCEDACTORS_API bool TryRegisterWithSubsystem(TNotNull<UInstancedActorsSubsystem*> Subsystem);

	/** True when the handle is valid and was issued by Subsystem itself; another subsystem's registration does not count. */
	INSTANCEDACTORS_API bool IsRegisteredWithSubsystem(TNotNull<const UInstancedActorsSubsystem*> Subsystem) const;

	/** The slot handle in GetRegisteredSubsystem(); invalid when not registered. */
	FInstancedActorsModifierVolumeHandle GetModifierVolumeHandle() const
	{
		return ModifierVolumeHandle;
	}

	/** The subsystem holding the registration; null when not registered, after a detach, or once that subsystem was destroyed. */
	const UInstancedActorsSubsystem* GetRegisteredSubsystem() const
	{
		return RegisteredSubsystem.Get();
	}

	/**
	 * Detaches from Subsystem (removes the subsystem slot and every manager registration) and clears the handle. An ensure and no change
	 * when this component is not registered with Subsystem.
	 * Called by EndPlay, by the subsystem's Deinitialize, and by TryRegisterWithSubsystem before it migrates to another subsystem. Game thread only.
	 * Public for UInstancedActorsSubsystem, the only caller outside this class.
	 */
	void UnregisterFromSubsystem(TNotNull<UInstancedActorsSubsystem*> Subsystem);

	// Records the registration, then adds this modifier to the managers already registered with InstancedActorSubsystem.
	// Called from UInstancedActorsSubsystem::AddModifierVolume only, which issues the handle; register through TryRegisterWithSubsystem.
	void OnAddedToSubsystem(TNotNull<UInstancedActorsSubsystem*> InstancedActorSubsystem
		, FInstancedActorsModifierVolumeHandle InModifierVolumeHandle);

	// Called on addition to Manager in AInstancedActorsManager::AddModifierVolume
	void OnAddedToManager(AInstancedActorsManager& Manager);

	// Called on removal from Manager in AInstancedActorsManager::RemoveModifierVolume
	void OnRemovedFromManager(AInstancedActorsManager& Manager);

	/**
	 * Executes Modifiers for all instances in Manager overlapped by this volume.
	 * 
	 * If the entire Manager is enveloped by this volume, UInstancedActorsModifierBase::ModifyAllInstances 
	 * will be called, providing a fast path opportunity for whole-manager modification. By default, this simply
	 * calls UInstancedActorsModifierBase::ModifyInstance for all instances.
	 * 
	 * For partial overlaps, UInstancedActorsModifierBase::ModifyInstance will be called for only
	 * those instances in Manager whos instance locations are contained within this volume.
	 * 
	 * @param Manager				The Manager to execute Modifiers on.
	 * @param InOutPendingModifiers	Bit-flag array with flag per Modifiers whether the modifier is pending execution 
	 * 								for Manager. 
	 * 								If the modifier can run (@see UInstancedActorsModifierBase::bRequiresSpawnedEntities)
	 * 								the bit-flag will be set false after execution.
	 * @return true if all pending modifiers were run, false if any remain pending.
	 */
	bool TryRunPendingModifiers(AInstancedActorsManager& Manager, TBitArray<>& InOutPendingModifiers);

	//~ Begin UObject overrides
	INSTANCEDACTORS_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~ End UObject overrides

	//~ Begin UActorComponent overrides
	INSTANCEDACTORS_API virtual void BeginPlay() override;
	INSTANCEDACTORS_API virtual void EndPlay(EEndPlayReason::Type Reason) override;
	//~ End UActorComponent overrides

	//~ Begin USceneComponent overrides
	INSTANCEDACTORS_API virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	//~ End USceneComponent overrides

	//~ Begin USceneComponent overrides
	INSTANCEDACTORS_API FPrimitiveSceneProxy* CreateSceneProxy() override;
	//~ End USceneComponent overrides

protected:

	// Removes this volume from every manager in ModifiedManagers. Leaves the subsystem slot alone.
	void RemoveFromModifiedManagers();

	// Clears the registration state when there is no live subsystem to detach from: nothing to do after the subsystem's Deinitialize
	// detached us or when we never registered; an ensure when the handle is still valid, since only a subsystem destroyed without
	// Deinitialize leaves one.
	void ClearRegistrationWithoutSubsystem();

	// The one place ModifierVolumeHandle and RegisteredSubsystem are cleared, so the pair cannot drift apart
	void ResetRegistration();

	UPROPERTY(Transient)
	FInstancedActorsModifierVolumeHandle ModifierVolumeHandle;

	// The subsystem ModifierVolumeHandle indexes into
	UPROPERTY(Transient)
	TWeakObjectPtr<UInstancedActorsSubsystem> RegisteredSubsystem;

	UPROPERTY(Transient)
	TArray<TWeakObjectPtr<AInstancedActorsManager>> ModifiedManagers;
};

/** A UInstancedActorsModifierVolumeComponent with a URemoveInstancedActorsModifier modifier pre-added to Modifiers */
UCLASS(MinimalAPI, Meta=(BlueprintSpawnableComponent))
class URemoveInstancesModifierVolumeComponent : public UInstancedActorsModifierVolumeComponent
{
	GENERATED_BODY()

	URemoveInstancesModifierVolumeComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
};
