// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimBlueprintTestFixtures.h"

#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "CoreGlobals.h"
#include "Factories/AnimBlueprintFactory.h"
#include "UObject/Package.h"

namespace UE::AnimationValidation::Tests::AnimBlueprint
{
	FFixture::FFixture(USkeleton& Skeleton)
		: FFixtureBase(TEXT("AnimBlueprint"))
	{
		UAnimBlueprintFactory* Factory = NewObject<UAnimBlueprintFactory>();
		Factory->ParentClass = UAnimInstance::StaticClass();
		Factory->TargetSkeleton = &Skeleton;

		Blueprint = Adopt(CastChecked<UAnimBlueprint>(Factory->FactoryCreateNew(UAnimBlueprint::StaticClass(), &GetPackage(), FName("ABP_Test"), AssetFlags, nullptr, GWarn)));
	}

	UObject* FFixture::GetAssetObject()
	{
		return Blueprint.Get();
	}
}
