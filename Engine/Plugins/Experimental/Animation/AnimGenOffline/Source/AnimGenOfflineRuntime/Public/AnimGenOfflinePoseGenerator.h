// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "Misc/FrameRate.h"
#include "AnimGenOfflineTargetPoseData.h"
#include "AnimGenOfflineMovementSource.h"
#include "AnimGenOfflinePoseGenerator.generated.h"

#define UE_API ANIMGENOFFLINERUNTIME_API

class UAnimGenOfflineGeneratorSection;
class UMovieScene;
class UControlRig;
struct FReferenceSkeleton;
struct FMovieSceneChannelProxyData;
struct FMovieSceneAudioTriggerChannel;

struct FAnimGenOfflinePoseTargetChannel
{
	FName Id;
	FMovieSceneAudioTriggerChannel* Channel = nullptr;
};

namespace UE::AnimGenOffline
{
	class FAnimGenOfflineGeneratorSectionEditor;
	class FAnimGenOfflineRegistry;

	// Create an instance of the most-derived (leaf) class of T, useful for classes defined in Python.
	// Note: if multiple leaf classes exist at the same level, the first one found is used.
	template <typename T>
	T* NewDerivedObject(UObject* Parent)
	{
		TArray<UClass*> Classes;
		GetDerivedClasses(T::StaticClass(), Classes);

		// Filter out abstract classes as they cannot be instantiated.
		Classes.RemoveAll([](const UClass* Class)
			{
				return Class && Class->HasAnyClassFlags(CLASS_Abstract);
			});

		if (Classes.IsEmpty())
		{
			return nullptr;
		}

		// Find the most-derived class (a class that has no children within our set).
		UClass* MostDerivedClass = nullptr;
		for (UClass* CandidateClass : Classes)
		{
			bool bHasChildInSet = false;
			for (UClass* OtherClass : Classes)
			{
				if (OtherClass != CandidateClass && OtherClass->IsChildOf(CandidateClass))
				{
					bHasChildInSet = true;
					break;
				}
			}

			if (!bHasChildInSet)
			{
				MostDerivedClass = CandidateClass;
				break;
			}
		}

		if (!MostDerivedClass)
		{
			return nullptr;
		}

		return NewObject<T>(Parent, MostDerivedClass, NAME_None, RF_Transient);
	}
}

// Controls how quality related generation properties are configured, for pose
// generators that support preset quality levels.
UENUM()
enum class EAnimGenOfflineQualityMode : uint8
{
	// The selected preset quality level drives the quality related properties.
	QualityLevel UMETA(DisplayName="Quality Level"),

	// The quality related properties are configured manually.
	Override
};

// Preset generation quality levels. Higher levels produce better results but take
// longer to generate. Each generator maps these to its own property values.
UENUM()
enum class EAnimGenOfflineQualityLevel : uint8
{
	Low,
	Medium,
	High
};

// A retarget chain a generator requires on its generation skeleton, applied to the auto-built IK Rig
// after characterization. The chain is added when missing or re-spanned onto these bones when present.
struct FAnimGenOfflineRetargetChainPatch
{
	FName ChainName;
	FName StartBoneName;
	FName EndBoneName;
};

// A generator diagnostic. Blocking warnings prevent generation, advisory warnings only inform the user.
struct FAnimGenOfflineGenerationWarning
{
	FName Code;
	FText Message;
	bool bBlocksGeneration = false;
};

UCLASS(Abstract, EditInlineNew, DefaultToInstanced, MinimalAPI)
class UAnimGenOfflinePoseGenerator : public UObject
{
	GENERATED_BODY()

public:
	UE_API virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR
	// Append diagnostics for the section's current inputs without loading assets or running inference.
	UE_API virtual void AnalyzeWarnings(const UAnimGenOfflineGeneratorSection& Section, TArray<FAnimGenOfflineGenerationWarning>& OutWarnings) const;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostEditUndo() override;
#endif

	UE_API virtual void Init();
	UE_API virtual void RegisterChannels(FMovieSceneChannelProxyData& Channels);
	UE_API virtual int32 GetPriority() const;
	UE_API virtual void CreateSequencerTracks();

	// Called when the section's animation is cleared, so a generator can drop any cached
	// per-generation state (such as debug visualization data). Base does nothing.
	UE_API virtual void OnAnimationCleared();

	// Whether this generator produces foot contact data. When true (default) the editor draws the markers
	// and the details panel shows the toggle. Override to return false to opt out of foot contact handling.
	UE_API virtual bool GetSupportsFootContacts() const;

	// Whether this generator uses target poses and target transforms. When true the editor samples and
	// draws them and feeds them as constraints. Base returns false, so generators opt in by overriding.
	UE_API virtual bool GetSupportsTargetPoses() const;

	// Whether this generator supports preset quality levels that drive its quality
	// related properties. Base returns false, so generators opt in by overriding.
	UE_API virtual bool GetSupportsQualityLevels() const;

	// The control rig asset this generator's skeleton was authored for, used as the default rig when a
	// Control Rig is added. Base returns an empty path, meaning the generator has no control rig.
	UE_API virtual FSoftObjectPath GetControlRigAssetPath() const;

	// Completes rig-specific absolute pose matching after backward solve without authoring keys.
	UE_API virtual void ApplyControlRigPoseImport(UControlRig& ControlRig, const FReferenceSkeleton& Skeleton,
		TConstArrayView<FTransform> ComponentSpacePose) const;

	// The skeletal mesh whose skeleton the model generates on. A path rather than a loaded mesh so the
	// class default object can answer it, which is what lets the Add Character dialog show a default
	// before any generator instance exists. Base returns an empty path, meaning the generator has no mesh
	// of its own and works directly on whatever mesh is bound.
	UE_API virtual FSoftObjectPath GetGenerationSkeletalMeshPath() const;

	// Channel whose keys flag frames to capture as target poses, or null when unsupported. Override to
	// return the owned channel. Paired with GetSupportsTargetPoses.
	UE_API virtual FMovieSceneAudioTriggerChannel* GetTargetPoseChannel();

	// Lists supported pose targets. IDs must be unique across generators sharing a track and never reused.
	// Overrides can add channels whose keys participate in the generator's target pose sampling.
	UE_API virtual void GetPoseTargetChannels(TArray<FAnimGenOfflinePoseTargetChannel>& OutChannels);

	// Channel whose keys flag frames to capture as target actor transforms, or null when unsupported.
	UE_API virtual FMovieSceneAudioTriggerChannel* GetTargetTransformChannel();

	// Whether the next generation consumes Target Transform constraints. The editor hides the viewport
	// markers while false. Base returns true, override when a mode of the generator ignores them.
	UE_API virtual bool GetUsesTargetTransforms() const;

	// Generators opt in when they can choose between generated movement and the Sequencer trajectory.
	UE_API virtual bool GetSupportsMovementSource() const;
	UFUNCTION()
	UE_API bool CanSelectMovementSource() const;
	UE_API EAnimGenOfflineMovementSource GetMovementSource() const;
	UE_API void SetMovementSource(EAnimGenOfflineMovementSource NewMovementSource);
	UE_API static FName GetMovementSourcePropertyName();

	// Whether this generator can derive the trajectory from its own generated motion and drive the actor
	// with it, which is what the generated trajectory line draws. Base returns false, so generators opt in.
	UE_API virtual bool GetSupportsTrajectoryDrivenActor() const;

	// Whether this generator accepts sparse end effector targets, which constrain a single limb and let
	// the model resolve the rest of the body, alongside whole-body target poses. Base returns false, so
	// generators opt in by overriding. Only meaningful when GetSupportsTargetPoses also returns true.
	UE_API virtual bool GetSupportsEndEffectorTargets() const;

	// Channel whose keys flag frames where Effector is an end effector target, or null when this generator
	// does not author that effector. Paired with GetSupportsEndEffectorTargets.
	UE_API virtual FMovieSceneAudioTriggerChannel* GetEffectorTargetChannel(EAnimGenOfflineEffector Effector);

	// Skeleton bone that roots Effector's chain, or NAME_None when unsupported. Drives which effector a
	// moved control rig control belongs to, and where the effector debug draw is anchored.
	UE_API virtual FName GetEffectorBoneName(EAnimGenOfflineEffector Effector) const;

	// Retarget chains the generation skeleton needs beyond what auto-characterization produces, since a
	// bone in no chain freezes at the retarget pose. Base returns empty, so generators opt in by overriding.
	// A view so per-frame callers pay no allocation, back it with storage that outlives the call.
	UE_API virtual TConstArrayView<FAnimGenOfflineRetargetChainPatch> GetRetargetChainPatches() const;

	// Frame rate of the model's sampling grid. Target poses and transforms snap their keys to it. Base
	// returns 30 fps, the AnimGenOffline default. Override when the model samples at a different rate.
	UE_API virtual FFrameRate GetModelFrameRate() const;

	// Actor-local axis the generated character visually faces. The target transform heading arrow draws
	// along this so it lines up with the character body. Base returns +X (UE forward), override per model.
	UE_API virtual FVector GetModelFacingAxis() const;

	UE_API void SetBounds(const FBox& NewBounds);
	UE_API const FBox& GetBounds() const;

	UE_API bool GetAnimateInPlace() const;
	UE_API UMovieScene* GetMovieScene() const;
	UE_API FGuid GetBindingGuid() const;

private:
#if WITH_EDITORONLY_DATA
	friend class UE::AnimGenOffline::FAnimGenOfflineRegistry;

	// Editor state follows its generator's lifetime and is neither serialized nor copied.
	UPROPERTY(Transient, DuplicateTransient, NonTransactional)
	TObjectPtr<UObject> EditorInstance;
#endif

protected:
	// Sequencer constrains the path throughout the section, generated animation supplies its own movement.
	UPROPERTY(EditAnywhere, Category="Movement", meta=(DisplayName="Movement Source", EditCondition="CanSelectMovementSource()", EditConditionHides))
	EAnimGenOfflineMovementSource MovementSource = EAnimGenOfflineMovementSource::Sequencer;

	// Should the generated animation be in place? When enabled the character stays at the origin,
	// done by resetting the root node transform for all frames.
	UPROPERTY()
	bool bAnimateInPlace = false;

	// The bounding box that contains the generated content.
	// This could be the bounds around the trajectory for example.
	UPROPERTY()
	FBox Bounds;
};

#undef UE_API
