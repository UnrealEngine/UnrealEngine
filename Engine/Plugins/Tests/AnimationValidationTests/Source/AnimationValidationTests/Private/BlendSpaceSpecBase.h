// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/BlendSpace.h"
#include "AnimationValidationSpecBase.h"
#include "BlendSpaceTestFixtures.h"
#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/UniquePtr.h"

#include "BlendSpaceSpecBase.generated.h"

class UBlendSpaceController;

namespace UE::AnimationValidation::Tests::BlendSpace
{
	/** Records every broadcast of the blend space's modified event */
	struct FNotifyRecorder
	{
		TArray<EBlendSpaceNotifyType> Types;
		FDelegateHandle Handle;

		void Bind(UBlendSpace& BlendSpace)
		{
			Handle = BlendSpace.GetModifiedEvent().AddLambda([this](UBlendSpace*, const EBlendSpaceNotifyType NotifyType, const FBlendSpaceNotifyPayload&)
			{
				Types.Add(NotifyType);
			});
		}

		void Unbind(UBlendSpace& BlendSpace)
		{
			BlendSpace.GetModifiedEvent().Remove(Handle);
		}

		void Clear()
		{
			Types.Reset();
		}

		int32 Count(const EBlendSpaceNotifyType NotifyType) const
		{
			int32 Occurrences = 0;
			for (const EBlendSpaceNotifyType Type : Types)
			{
				if (Type == NotifyType)
				{
					++Occurrences;
				}
			}

			return Occurrences;
		}
	};
}

/**
 * What every blend space spec starts from: a blend space of the class SetupFixture is given per It; the Define adds the samples through the handle's Sample().
 * It checks nothing at teardown; a spec that edits asserts what the edit must leave.
 */
UCLASS(Abstract)
class UAnimationValidationSpec_BlendSpaceFixtureBase : public UAnimationValidationSpecBase
{
	GENERATED_BODY()

protected:
	// An empty blend space of the class on the shared skeleton
	void SetupFixture(const UClass* BlendSpaceClass = UBlendSpace::StaticClass());
	void TeardownFixture();

	// Runs once the fixture is built
	virtual void OnSetupFixture() {}
	// Runs after the log capture has ended and before the fixture is destroyed
	virtual void OnTeardownFixture() {}

	UBlendSpace& BlendSpace();
	UBlendSpaceController& Controller();
	FBlendSample Sample(int32 SampleIndex);

	TUniquePtr<UE::AnimationValidation::Tests::BlendSpace::FFixture> Fixture;
	FName LogCategory = NAME_None;
};

/**
 * What the editing specs add: the controller log captured, a recorder of the modified event, and a validator that finds nothing when the It ends unless the It says so.
 */
UCLASS(Abstract)
class UAnimationValidationSpec_BlendSpaceBase : public UAnimationValidationSpec_BlendSpaceFixtureBase
{
	GENERATED_BODY()

public:
	UAnimationValidationSpec_BlendSpaceBase();

protected:
	virtual void OnSetupFixture() override;
	virtual void OnTeardownFixture() override;

	TUniquePtr<UE::AnimationValidation::Tests::BlendSpace::FNotifyRecorder> Recorder;
	// Cleared by an It that deliberately ends in a state with a catalogue row; an It that removed every sample is exempt by itself
	bool bExpectValidAsset = true;
};
