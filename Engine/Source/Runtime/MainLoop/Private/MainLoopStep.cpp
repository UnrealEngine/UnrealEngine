// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MainLoopStep.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Templates/Function.h"

#include <atomic>

namespace UE::MainLoop
{

static UE::FMutex GAutoStepsMutex;
// Newest first.
static FAutoStep* GAutoSteps = nullptr;
// Moves on when a step registers and when a module loads or unloads, which is when a loop has registered steps to take.
static std::atomic<uint32> GAutoStepsVersion = 0;

FAutoStep::FAutoStep(const FStep& InStep, const ANSICHAR* InModule)
	: Step(InStep)
	, Module(InModule)
{
	UE::TUniqueLock Lock(GAutoStepsMutex);
	LinkHead(GAutoSteps);
	Serial = ++GAutoStepsVersion;
}

FAutoStep::~FAutoStep()
{
	UE::TUniqueLock Lock(GAutoStepsMutex);
	Unlink();
}

void FAutoStep::MarkChanged()
{
	++GAutoStepsVersion;
}

uint32 FAutoStep::Visit(uint32 SeenVersion, TFunctionRef<void(const FAutoStep&)> Visitor)
{
	const uint32 Version = GAutoStepsVersion.load();
	if (Version != SeenVersion)
	{
		UE::TUniqueLock Lock(GAutoStepsMutex);
		for (const FAutoStep* AutoStep = GAutoSteps; AutoStep; AutoStep = AutoStep->GetNextLink())
		{
			Visitor(*AutoStep);
		}
	}
	return Version;
}

} // namespace UE::MainLoop
