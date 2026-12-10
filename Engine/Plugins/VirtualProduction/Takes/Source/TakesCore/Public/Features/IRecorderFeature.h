// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Features/IModularFeature.h"
#include "Templates/SharedPointer.h"
#include "Containers/UnrealString.h"
#include "IAnimRecorderInstance.h"

class USceneComponent;
class USkeletalMeshComponent;

namespace UE::RecordFeatures
{

/**
 * Experimental Modular Feature to support modular recording features.
 * This allows for using different animation recorders and customizing how recorded assets and animations are saved.
 * 
 * This is highly experimental and subject to change or removal without notice or warning.
 * This is for internal use only.
 */
class UE_EXPERIMENTAL(5.8, "This is an experimental class and should only be used internally. Subject to change or removal.") IRecorderFeature : public IModularFeature
{
public:
	virtual ~IRecorderFeature() = default;

	/**
	 * Return false to skip recording animation for this component entirely, so that no animation asset,
	 * track or section is created for it.
	 */
	virtual bool ShouldRecordAnimationForComponent(const USkeletalMeshComponent* InComponent) const { return true; }

	/**
	 * Return false to skip recording a transform track for this component, so that its per-frame transform relative to its owning actor is not captured.
	 * Note that root component transforms are recorded through the actor directly.
	 */
	virtual bool ShouldRecordNonRootComponentTransform(const USceneComponent* InComponent) const = 0;

	/** Get a new instance of an IAnimRecorderInstance. */
	virtual TSharedPtr<UE::AnimationRecording::IAnimRecorderInstance> MakeAnimationRecorderInstance() const = 0;

	/** 
	 * Save the animation recorded that has been recorded by the given IAnimRecorderInstance. 
	 * 
	 * Returns if the animation was successfuly recorded.
	 */
	virtual bool SaveAnimationRecording(TSharedPtr<UE::AnimationRecording::IAnimRecorderInstance> InFromRecorder, const FString& InToPackagePath) const = 0;

	/**
	 * Fully capture and save a UObject as an asset. This will serialize and write the UObject to disk at PackageName.
	 * The final output path that it was captured to is written to OutCapturedPath.
	 * 
	 * Returns if the object was successfully saved.
	 */
	virtual bool SaveAsset(UObject* InObject, const FString& PackageName, FString& OutCapturedPath) const = 0;
};

} // namespace UE::RecordFeatures
