// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MainLoop.h"

#include "MainLoopPlanner.h"

namespace UE::MainLoop
{

FLoop::FLoop(FContext& InContext)
	: Planner(MakePimpl<FPlanner>(*this, InContext))
{
}

FLoop::~FLoop() = default;

void FLoop::Add(const FStep& Step)
{
	Planner->Add(MakeArrayView(&Step, 1));
}

void FLoop::Add(TConstArrayView<FStep> InSteps)
{
	Planner->Add(InSteps);
}

void FLoop::AddRegistered()
{
	Planner->AddRegistered();
}

void FLoop::Require(TConstArrayView<FStepId> Ids)
{
	Planner->Require(Ids);
}

bool FLoop::Init()
{
	return Planner->Init();
}

void FLoop::Update()
{
	Planner->Update();
}

void FLoop::Exit()
{
	Planner->Exit();
}

void FLoop::DumpPlan(FStringBuilderBase& Out) const
{
	Planner->DumpPlan(Out);
}

FContext& FLoop::GetContext() const
{
	return Planner->Context;
}

} // namespace UE::MainLoop
