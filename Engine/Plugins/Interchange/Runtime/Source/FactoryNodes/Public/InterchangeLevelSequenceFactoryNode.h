// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

#include "InterchangeLevelSequenceFactoryNode.generated.h"

#define UE_API INTERCHANGEFACTORYNODES_API

/** What to do when the object binding an animation track is imported onto already has a track of the same type. */
UENUM(BlueprintType)
enum class EInterchangeLevelSequenceTrackCollision : uint8
{
	/** Add a new section to the existing track, on its own row. */
	AppendSection UMETA(DisplayName = "Append Section"),
	/** Add a second track of the same type to the binding, and put the animation in it. */
	AppendTrack UMETA(DisplayName = "Append Track"),
	/** Discard the existing animation data and replace it with the imported animation. */
	Replace UMETA(DisplayName = "Replace"),
	/** Leave the existing track untouched and discard the imported animation. */
	Ignore UMETA(DisplayName = "Ignore"),
};

UCLASS(MinimalAPI, BlueprintType)
class UInterchangeLevelSequenceFactoryNode : public UInterchangeFactoryBaseNode
{
	GENERATED_BODY()

	UE_API UInterchangeLevelSequenceFactoryNode();

public:
	static FStringView StaticAssetTypeName()
	{
		return TEXT("LevelSequenceFactory");
	}

	/**
	 * Return the node type name of the class, we use this when reporting errors
	 */
	virtual FString GetTypeName() const override
	{
		const FString TypeName = TEXT("LevelSequenceFactoryNode");
		return TypeName;
	}

	/** Get the class this node want to create */
	UE_API virtual class UClass* GetObjectClass() const override;

	/**
	 * This function allow to retrieve the number of track dependencies for this object.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API int32 GetCustomAnimationTrackUidCount() const;

	/**
	 * This function allow to retrieve the track dependency for this object.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API void GetCustomAnimationTrackUids(TArray<FString>& OutAnimationTrackUids) const;

	/**
	 * This function allow to retrieve one track dependency for this object.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API void GetCustomAnimationTrackUid(const int32 Index, FString& OutAnimationTrackUid) const;

	/**
	 * Add one track dependency to this object.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool AddCustomAnimationTrackUid(const FString& AnimationTrackUid);

	/**
	 * Remove one track dependency from this object.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool RemoveCustomAnimationTrackUid(const FString& AnimationTrackUid);

	/**
	 * Set the frame rate for the animations in the level sequence.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool SetCustomFrameRate(const float& AttributeValue);

	/**
	 * Get the frame rate for the animations in the level sequence.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool GetCustomFrameRate(float& AttributeValue) const;

	/**
	 * Set the existing Level Sequence asset that the animation tracks should be added to. When this is set, no new
	 * Level Sequence asset is created, and the target's frame rate and playback range are left untouched.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool SetTargetLevelSequence(const FSoftObjectPath& AttributeValue);

	/**
	 * Get the existing Level Sequence asset that the animation tracks should be added to.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool GetTargetLevelSequence(FSoftObjectPath& AttributeValue) const;

	/**
	 * Set what to do when the object binding an animation track is imported onto already has a track of the same type.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool SetTrackCollisionHandling(const EInterchangeLevelSequenceTrackCollision& AttributeValue);

	/**
	 * Get what to do when the object binding an animation track is imported onto already has a track of the same type.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool GetTrackCollisionHandling(EInterchangeLevelSequenceTrackCollision& AttributeValue) const;

	/**
	 * Set whether new object bindings may be added to the Level Sequence. When false, animation is only imported
	 * onto object bindings that already exist.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool SetAllowCreatingBindings(const bool& AttributeValue);

	/**
	 * Get whether new object bindings may be added to the Level Sequence.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool GetAllowCreatingBindings(bool& AttributeValue) const;

	/**
	 * Set whether new tracks may be added to the object bindings. When false, animation is only imported onto
	 * tracks that already exist on the target object binding.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool SetAllowCreatingTracks(const bool& AttributeValue);

	/**
	 * Get whether new tracks may be added to the object bindings.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool GetAllowCreatingTracks(bool& AttributeValue) const;

	/**
	 * Restricts the actors that the animation may be bound to, and gives them priority over the actors created by the
	 * import. When empty, any actor matching a source scene node can be bound.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API bool AddBindableActor(const FString& ActorObjectPath);

	/**
	 * Retrieve the actors that the animation may be bound to.
	 */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | LevelSequenceFactory")
	UE_API void GetBindableActors(TArray<FString>& OutActorObjectPaths) const;

private:
	IMPLEMENT_NODE_ATTRIBUTE_KEY(FrameRate);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(TargetLevelSequence);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(TrackCollisionHandling);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AllowCreatingBindings);
	IMPLEMENT_NODE_ATTRIBUTE_KEY(AllowCreatingTracks);

	UE::Interchange::TArrayAttributeHelper<FString> CustomAnimationTrackUids;
	UE::Interchange::TArrayAttributeHelper<FString> BindableActors;
};

#undef UE_API
