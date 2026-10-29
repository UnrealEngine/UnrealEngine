// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "MovieSceneBindingProxy.h"
#include "Misc/EngineVersionComparison.h"

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6,0,0)
#include "ToolsetCore/ToolsetProvider.h"
#endif

#include "GameplayCamerasEditorSubsystem.generated.h"

// Script access needs ToolsetCore and AssetScriptingUtils, which are new in 6.0. UHT evaluates this condition too.
#if UE_VERSION_NEWER_THAN_OR_EQUAL(6,0,0)

class ISequencer;
class UMovieScenePropertyTrack;

/** A Gameplay Camera parameter that Sequencer can key on a camera component binding. */
USTRUCT(BlueprintType)
struct FGameplayCameraKeyableParameter
{
	GENERATED_BODY()

	/** The parameter as passed to AddCameraParameterTrack, such as "FocalLength". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString ParameterName;

	/** As the binding's Camera Parameters menu shows it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString DisplayName;

	/** The property path a track for this parameter keys, such as "CameraRigReference.Parameters.FocalLength.Value". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString PropertyPath;

	/** The C++ type of the keyed value, such as "double" or "FVector". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString PropertyType;
};

/**
 * Script access to Gameplay Cameras editing. Camera parameter functions act on a binding to a Gameplay Camera or
 * Gameplay Camera Rig component, in a sequence that is open and focused in Sequencer, as the binding's menus do.
 */
UCLASS(MinimalAPI)
class UGameplayCamerasEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:

	/** List the camera parameters the binding's Camera Parameters menu offers to key. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	GAMEPLAYCAMERASEDITOR_API TArray<FGameplayCameraKeyableParameter> GetKeyableCameraParameters(const FMovieSceneBindingProxy& Binding);

	/**
	 * Add a track for a camera parameter as the binding's Camera Parameters menu does; Sequencer chooses the track type
	 * and sets it up. Like the menu, the new track gets the parameter's current value as a key at the current time, or as
	 * its default when Sequencer's Auto Set Track Defaults setting is on. If the parameter already has a track, returns it
	 * unchanged.
	 * @param ParameterName A ParameterName from GetKeyableCameraParameters.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	GAMEPLAYCAMERASEDITOR_API UMovieScenePropertyTrack* AddCameraParameterTrack(const FMovieSceneBindingProxy& Binding, const FString& ParameterName);

	//~ USubsystem interface
	GAMEPLAYCAMERASEDITOR_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	GAMEPLAYCAMERASEDITOR_API virtual void Deinitialize() override;

	//~ IToolsetProvider interface
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}
	GAMEPLAYCAMERASEDITOR_API virtual UObject* ResolveToolDispatchTarget() const override;

private:

	void OnSequencerCreated(TSharedRef<ISequencer> InSequencer);

	/** The open Sequencer focused on the binding's sequence, or null after raising a scripting error. */
	TSharedPtr<ISequencer> FindSequencerForBinding(const FMovieSceneBindingProxy& Binding, bool bRequireWritable);

	FDelegateHandle OnSequencerCreatedHandle;

	TArray<TWeakPtr<ISequencer>> Sequencers;
};

#endif  // >=6.0.0
