// Copyright Epic Games, Inc. All Rights Reserved.

#include "EngineLoop.h"

#include "EngineLoopPlanner.h"

namespace UE::EngineLoop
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

} // namespace UE::EngineLoop
