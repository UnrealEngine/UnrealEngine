// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/SoftObjectPath.h"

#include "SkeletalMeshDefaultModifierStackUserData.generated.h"

namespace verse { class modifier_stack; }

#define UE_API ENTITYSKELETALANIMATION_API

/**
 * Serializable description of one default modifier. The live verse modifier graph cannot
 * round-trip through standard serialization, so this plain descriptor is what persists.
 */
USTRUCT()
struct FSkeletalMeshDefaultModifierDesc
{
	GENERATED_BODY()

	UPROPERTY()
	FSoftClassPath ModifierClass;

	// Source animation asset. Digest-time seeding references the generated skeletal_animation
	// class through this path (FindVerseAssetDecl); the class itself is not addressable there.
	UPROPERTY()
	FSoftObjectPath AnimationAsset;
};

/**
 * Stores a skeletal mesh's authored default skeleton modifier stack.
 *
 * The live stack (DefaultModifiers) is a transient editing buffer; PersistedModifiers is the
 * on-disk source of truth, captured on save and rebuilt into the live stack on load (editor
 * preview).
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Skeletal Mesh Default Modifier Stack User Data"))
class USkeletalMeshDefaultModifierStackUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	/** On-disk source of truth: one descriptor per authored default modifier, in stack order. */
	UPROPERTY()
	TArray<FSkeletalMeshDefaultModifierDesc> PersistedModifiers;

	/** Live, transient editing stack (a verse::modifier_stack; typed UObject since UHT cannot name Verse types). */
	UPROPERTY(EditAnywhere, Instanced, Transient, Category = Animation)
	TObjectPtr<UObject> DefaultModifiers;

	/** Live stack cast to verse::modifier_stack (may be null). */
	UE_API verse::modifier_stack* GetDefaultModifierStack() const;

	/** Live stack, lazily created. */
	UE_API verse::modifier_stack* GetOrCreateDefaultModifierStack();

#if WITH_EDITOR
	/**
	 * Ensure the live preview stack exists and reflects PersistedModifiers. Called lazily by the
	 * editor UI and it is the only consumer). Retries on next call if Verse classes aren't resolvable yet.
	 */
	UE_API void EnsureLiveStack();
#endif

	/** True if the live stack has at least one entry. */
	UE_API bool HasAnyModifiers() const;

	/**
	 * Add to the owning mesh while holding >=1 modifier, remove when empty. The user data
	 * persists only while it has content.
	 */
	UE_API void AddToOrRemoveFromMesh();

	/** Rebuild PersistedModifiers from the live stack. Caller must ensure the live stack is authoritative (see PreSave). */
	UE_API void ReadFromStack();

	/**
	 * Add PersistedModifiers to TargetStack. Atomic: adds nothing and returns false if any class
	 * is not resolvable yet (Verse content not built).
	 */
	UE_API bool WriteToStack(verse::modifier_stack* TargetStack) const;

	//~ UObject interface
	UE_API virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	UE_API virtual void PostLoad() override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif

private:
	/**
	 * True when the live stack is safe to capture on save. PostLoad sets it false while a non-empty
	 * descriptor awaits rebuild -- guards PreSave from capturing an empty preview stack over real
	 * on-disk data.
	 */
	bool bLiveStackRebuilt = true;
};

#undef UE_API
