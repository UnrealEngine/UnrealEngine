// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendSpaceSpecBase.h"

#include "Animation/BlendSpace.h"
#include "BlendSpaceController.h"
#include "BlendSpaceScriptingLibrary.h"
#include "BlendSpaceTestFixtures.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendSpaceSpecBase)

using namespace UE::AnimationValidation::Tests;
using namespace UE::AnimationValidation::Tests::BlendSpace;

void UAnimationValidationSpec_BlendSpaceFixtureBase::SetupFixture(const UClass* BlendSpaceClass)
{
	SetupSpec(LogCategory);
	Fixture = MakeUnique<FFixture>(BlendSpaceClass);
	FixtureTypes::SetupEmptyBlendSpace(*Fixture, Shared::TestSkeleton());
	OnSetupFixture();
}

void UAnimationValidationSpec_BlendSpaceFixtureBase::TeardownFixture()
{
	TeardownSpec();
	OnTeardownFixture();

	if (Fixture.IsValid())
	{
		Fixture->Destroy();
	}
	Fixture.Reset();
}

UBlendSpace& UAnimationValidationSpec_BlendSpaceFixtureBase::BlendSpace()
{
	return *Fixture->BlendSpace;
}

UBlendSpaceController& UAnimationValidationSpec_BlendSpaceFixtureBase::Controller()
{
	return *UBlendSpaceScriptingLibrary::GetController(&BlendSpace());
}

UAnimationValidationSpec_BlendSpaceBase::UAnimationValidationSpec_BlendSpaceBase()
{
	LogCategory = FName("LogBlendSpaceController");
}

void UAnimationValidationSpec_BlendSpaceBase::OnSetupFixture()
{
	bExpectValidAsset = true;
	Recorder = MakeUnique<FNotifyRecorder>();
	Recorder->Bind(BlendSpace());
}

void UAnimationValidationSpec_BlendSpaceBase::OnTeardownFixture()
{
	if (Fixture.IsValid())
	{
		// An It that removed every sample leaves an empty blend space, which the validator reports whatever the It did
		if (bExpectValidAsset && BlendSpace().GetNumSamples() > 0)
		{
			AssertValidatesClean(BlendSpace());
		}

		if (Recorder.IsValid())
		{
			Recorder->Unbind(BlendSpace());
		}
	}
	Recorder.Reset();
}

FBlendSample UAnimationValidationSpec_BlendSpaceFixtureBase::Sample(const int32 SampleIndex)
{
	FBlendSample Result;
	AssertTrue(FString::Printf(TEXT("sample %d exists"), SampleIndex), BlendSpace().GetSample(SampleIndex, Result));
	return Result;
}
