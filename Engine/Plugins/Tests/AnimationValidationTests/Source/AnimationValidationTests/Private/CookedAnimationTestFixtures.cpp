// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookedAnimationTestFixtures.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"

namespace UE::AnimationValidation::Tests::CookedAnimation
{
	UPackage* MakeCookedPackage()
	{
		UPackage* Package = FFixtureBase::MakePackage(TEXT("Cooked"));
		Package->SetPackageFlags(PKG_Cooked | PKG_FilterEditorOnly);
		Package->bIsCookedForEditor = true;

		return Package;
	}

	FAnimSequenceHandle AddCookedSequence(FFixtureBase& Fixture, USkeleton& Skeleton)
	{
		UPackage* CookedPackage = Fixture.Adopt(MakeCookedPackage()).Get();

		// The pointer handle runs no setup: a cooked sequence has no data model to populate
		FAnimSequenceHandle Sequence = Fixture.AddInside<UAnimSequence>(CookedPackage, TEXT("Seq_Cooked"));
		Sequence->SetSkeleton(&Skeleton);

		return Sequence;
	}

	FFixture::FFixture()
		: FFixtureBase(TEXT("CookedAnimation"))
		, Skeleton(Add<USkeleton>(TEXT("SK_Cooked")))
		, Sequence(AddCookedSequence(*this, *Skeleton.SingleBone()))
	{
	}

	UObject* FFixture::GetAssetObject()
	{
		return Sequence.Get();
	}
}
