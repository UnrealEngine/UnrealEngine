// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "PoseSearch/PoseSearchInteractionIsland.h"
#include "PoseSearchInteractionLibrary.generated.h"

// input for MotionMatchInteraction_Pure: it declares that the associated character ("AnimContext" that could be an AnimInstance or an AnimNextCharacterComponent)
// is willing to partecipate in an interaction described by a UMultiAnimAsset (derived by UPoseSearchInteractionAsset) contained in the UPoseSearchDatabase Database
// with one of the roles in RolesFilter (if empty ANY of the Database roles can be taken) the MotionMatchInteraction_Pure will ultimately setup a motion matching query
// using looking for the pose history "PoseHistoryName" to gather bone and trajectory positions for this character for an interaction to be valid,
// the query needs to find all the other interacting characters within BroadPhaseRadius, and reach a maximum cost of MaxCost
// Experimental, this feature might be removed without warning, not for production use
USTRUCT(Experimental, BlueprintType, Category = "Animation|Pose Search")
struct POSESEARCH_API FPoseSearchInteractionAvailability
{
	GENERATED_BODY()

	// Database describing the interaction. It'll contains multi character UMultiAnimAsset and a schema with multiple skeletons with associated roles
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	TObjectPtr<UPoseSearchDatabase> Database;

	// in case this availability Database is valid (not null), Tag (if IsTagValid()) is used to flag the Database with a specific name. Different availabilities can share the same Tag.
	// in case this availability Database is NOT valid, we use the valid Tag to figure out all the possible databases that can be assigned to this availability from all the published availabilities.
	// The reason behind Tag is, for example, to be able to have NPCs been able to interact with a main character (MC), without the MC having a direct dependency to the database used 
	// for the interaction allowing those NPCs to be contextually loaded/unloaded, streamed in/out, with the obvious advantages for the the memory managment of the "payload" database.
	// Another reason for Tag, is to facilitate the setup of interactions, where the MC have to publish only one availability with its own assigned Role (in RolesFilter) 
	// automatically contextually resolved in multiple different types of possible databases: it could be MC-NPC, MC-Vehicle, MC-Whatever
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	FName Tag;

	// roles the character is willing to take to partecipate in this interaction. If empty ANY of the Database roles can be taken
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	TArray<FName> RolesFilter;

	// the associated character to this FPoseSearchInteractionAvailability will partecipate in an interaction only if all the necessary roles gest assigned to character within BroadPhaseRadius centimeters
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	float BroadPhaseRadius = 500.f;

	// if true, the system will disable collsions between interacting characters
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	bool bDisableCollisions = false;

	// the Actor with the higher TickPriority of any Availability request will be elected as the MainActor of the interaction island (containing all the actors that could interact with each other)
	// the main Actor will tick first and all the other interacting actors will tick after in a concurrently from each other. TickPriority is useful if your setup is already enforcing tick dependency 
	// between actors, and the motion matching interaction system needs to play nicely with them.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	int32 TickPriority = UE::PoseSearch::DefaultTickPriority;

	bool IsTagValid() const { return !Tag.IsNone(); }

	bool operator==(const FPoseSearchInteractionAvailability& Other) const
	{
		return Database == Other.Database
			&& Tag == Other.Tag
			&& RolesFilter == Other.RolesFilter
			&& BroadPhaseRadius == Other.BroadPhaseRadius
			&& bDisableCollisions == Other.bDisableCollisions
			&& TickPriority == Other.TickPriority;
	}
};

// Experimental, this feature might be removed without warning, not for production use
USTRUCT(Experimental, BlueprintType, Category="Animation|Pose Search")
struct POSESEARCH_API FPoseSearchInteractionBlueprintResult
{
	GENERATED_BODY()
public:

	// animation assigned to this character to partecipate in the interaction
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	TObjectPtr<UObject> SelectedAnimation = nullptr;
	
	// SelectedAnimation associated time
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	float SelectedTime = 0.f;
	
	// SelectedAnimation at SelectedTime is from the continuing pose search
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	bool bIsContinuingPoseSearch = false;

	// SelectedAnimation associated play rate
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	float WantedPlayRate = 0.f;

	// SelectedAnimation associated looping state
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	bool bLoop = false;
	
	// SelectedAnimation associated mirror state
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	bool bIsMirrored = false;
	
	// SelectedAnimation associated BlendParameters (if SelectedAnimation is a UBlendSpace)
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	FVector BlendParameters = FVector::ZeroVector;

	// selected SelectedDatabase for this character interaction
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	TWeakObjectPtr<const UPoseSearchDatabase> SelectedDatabase = nullptr;

	// associated motion matching search cost for this result
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	float SearchCost = MAX_flt;

	// assigned role to this character (AnimInstance)
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	FName Role;

	// cached actors root transforms for all the roles in SelectedAnimation (as UMultiAnimAsset). If the role is missing because optional the ActorRootTransform will be identity
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	TArray<FTransform> ActorRootTransforms;

	// cached actors root bone transforms for all the roles in SelectedAnimation (as UMultiAnimAsset). If the role is missing because optional the ActorRootBoneTransform will be identity
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category=State)
	TArray<FTransform> ActorRootBoneTransforms;

	// AnimContexts involved in this interaction for all the roles in SelectedAnimation (as UMultiAnimAsset). If the role is missing because optional the AnimContext will be null
	// BE CAREFUL HOW YOU USE THEM! since accessing data from other actors without proper tick dependencies leads to threading problems!
	TArray<TWeakObjectPtr<const UObject>> AnimContexts;
};

// Experimental, this feature might be removed without warning, not for production use
UCLASS(Experimental)
class POSESEARCH_API UPoseSearchInteractionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	// function publishing this character (via its AnimInstance) FPoseSearchInteractionAvailability to the UPoseSearchInteractionSubsystem,
	// FPoseSearchInteractionAvailability represents the character availability to partecipate in an interaction with other characters for the next frame.
	// that means there will always be one frame delay between publiching availabilities and getting a result back from MotionMatchInteraction_Pure!
	// 
	// if FPoseSearchInteractionBlueprintResult has a valid SelectedAnimation, this will be the animation assigned to this character to partecipate in this interaction.
	// additional interaction properties, like assigned role, SelectedAnimation time, SearchCost, etc can be found within the result
	// ContinuingProperties are used to figure out the continuing pose and bias it accordingly. ContinuingProperties can reference directly the UMultiAnimAsset
	// or any of the roled UMultiAnimAsset::GetAnimationAsset, and the UPoseSearchInteractionSubsystem will figure out the related UMultiAnimAsset
	// PoseHistoryName is the name of the pose history node used for the associated motion matching search
	// if bValidateResultAgainstAvailabilities is true, the result will be invalidated if doesn't respect the new availabilities
	UFUNCTION(Experimental, BlueprintPure, Category = "Animation|Pose Search", meta = (BlueprintThreadSafe))
	static FPoseSearchInteractionBlueprintResult MotionMatchInteraction_Pure(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FPoseSearchContinuingProperties ContinuingProperties, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities = true);

	// BlueprintCallable version of MotionMatchInteraction_Pure
	UFUNCTION(Experimental, BlueprintCallable, Category = "Animation|Pose Search", meta = (BlueprintThreadSafe))
	static FPoseSearchInteractionBlueprintResult MotionMatchInteraction(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FPoseSearchContinuingProperties ContinuingProperties, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities = true);

	static void MotionMatchInteraction(FPoseSearchInteractionBlueprintResult& Result, const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, const FPoseSearchContinuingProperties& ContinuingProperties, FName PoseHistoryName, const UE::PoseSearch::IPoseHistory* PoseHistory, bool bValidateResultAgainstAvailabilities = true);

	static FPoseSearchInteractionBlueprintResult GetCachedInteraction(const UObject* AnimContext, bool bCompareOwningActors = false);
	
	UFUNCTION(Experimental, BlueprintPure, Category = "Animation|Pose Search", meta = (BlueprintThreadSafe))
	static FPoseSearchContinuingProperties GetMontageContinuingProperties(UAnimInstance* AnimInstance);
};