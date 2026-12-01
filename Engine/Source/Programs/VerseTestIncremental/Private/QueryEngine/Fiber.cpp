// Copyright Epic Games, Inc. All Rights Reserved.

#include "QueryEngine/Fiber.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"
#include "Windows/WindowsHWrapper.h"

static thread_local FFiber* GCurrentFiber = nullptr;

FFiber::FFiber(TUniqueFunction<void()>&& InBody)
	: Body(MoveTemp(InBody))
{
	Handle = ::CreateFiber(0, &FFiber::FiberMain, this);
	check(Handle);
}

FFiber::~FFiber()
{
	check(GCurrentFiber != this);
	::DeleteFiber(Handle);
}

void FFiber::Resume()
{
	check(!bFinished);

	if (!::IsThreadAFiber())
	{
		::ConvertThreadToFiber(nullptr);
	}

	ResumedFrom = ::GetCurrentFiber();
	PreviousFiber = GCurrentFiber;
	GCurrentFiber = this;

	::SwitchToFiber(Handle);
}

void FFiber::Suspend()
{
	FFiber* Fiber = GCurrentFiber;
	check(Fiber);

	GCurrentFiber = Fiber->PreviousFiber;
	::SwitchToFiber(Fiber->ResumedFrom);
}

void FFiber::FiberMain(void* Parameter)
{
	FFiber* Fiber = static_cast<FFiber*>(Parameter);

	Fiber->Body();
	Fiber->bFinished = true;

	// Returning from here would exit the thread.
	Suspend();
	checkNoEntry();
}
