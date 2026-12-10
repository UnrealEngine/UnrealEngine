// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationTestFixtures.h"
#include "AnimationValidationTestHarnessLibrary.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class FAnimationValidationTestsModule : public IModuleInterface
{
public:
	virtual void ShutdownModule() override
	{
		UAnimationValidationTestHarnessLibrary::EndLogCapture();
		UE::AnimationValidation::Tests::Shared::Release();
	}
};

IMPLEMENT_MODULE(FAnimationValidationTestsModule, AnimationValidationTests);
