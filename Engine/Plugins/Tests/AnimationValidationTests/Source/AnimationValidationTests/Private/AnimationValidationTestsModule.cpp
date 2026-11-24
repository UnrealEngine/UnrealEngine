// Copyright Epic Games, Inc. All Rights Reserved.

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
