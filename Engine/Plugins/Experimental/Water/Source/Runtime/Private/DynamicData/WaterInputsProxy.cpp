// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterInputsProxy.h"

#include "RenderingThread.h"
#include "Async/Async.h"
#include "Inputs/WaterInputProxy.h"
#include "Misc/AssertionMacros.h"

TConstArrayView<const FWaterInputProxy*> FWaterInputsProxy::GetInputs(FWaterStageTypeId StageType) const
{
	SortInputs();

	const TArray<const FWaterInputProxy*>* List = StageInputs.Find(StageType);
	return List ? MakeArrayView(*List) : TConstArrayView<const FWaterInputProxy*>();
}

void FWaterInputsProxy::SortInputs() const
{
	if (!bInputListsDirty)
	{
		return;
	}

	TArray<const FRegisteredInput*> OrderedInputs;
	OrderedInputs.Reserve(RegisteredInputs.Num());
	for (const FRegisteredInput& Entry : RegisteredInputs)
	{
		OrderedInputs.Add(&Entry);
	}

	OrderedInputs.StableSort([](const FRegisteredInput& A, const FRegisteredInput& B) { return A.SortOrder < B.SortOrder; });
	TArray<const FWaterInputProxy*> InputList;
	InputList.Reserve(OrderedInputs.Num());

	for (const FRegisteredInput* Entry : OrderedInputs)
	{
		InputList.Add(&Entry->Input.Get());
	}

	BuildInputLists(InputList);
}

void FWaterInputsProxy::BuildInputLists(TConstArrayView<const FWaterInputProxy*> InInputs) const
{
	if (!ensureMsgf(InputConsumptionDepth == 0, TEXT("Cannot rebuild water input lists while they are in use.")))
	{
		return;
	}

	bInputListsDirty = false;
	AllInputs.Reset(InInputs.Num());
	AllInputs.Append(InInputs.GetData(), InInputs.Num());

	StageInputs.Reset();

	for (const FWaterInputProxy* Input : AllInputs)
	{
		for (FWaterStageTypeId StageType : Input->GetSupportedStages())
		{
			StageInputs.FindOrAdd(StageType).AddUnique(Input);
		}
	}

	for (TPair<FWaterStageTypeId, TArray<const FWaterInputProxy*>>& Entry : StageInputs)
	{
		// Start from registration order independently for every stage, including ties with different blend behavior.
		Entry.Value.StableSort([StageType = Entry.Key](const FWaterInputProxy& A, const FWaterInputProxy& B)
		{
			if (A.GetPriority() != B.GetPriority())
			{
				return A.GetPriority() < B.GetPriority();
			}

			return !A.UsesBlend(StageType) && B.UsesBlend(StageType);
		});
	}

	RefreshInputBounds();
}

void FWaterInputsProxy::RefreshInputBounds() const
{
	if (bInputListsDirty)
	{
		SortInputs();
		return;
	}

	if (!ensureMsgf(InputConsumptionDepth == 0, TEXT("Cannot rebuild water input lists while they are in use.")))
	{
		return;
	}

	DisplacementInputs.Initialize(GetInputs(GetWaterStageTypeId<FWaterStageDisplacement>()));
}

struct FWaterInputRegistration::FState
{
	FState(EReleaseThread InReleaseThread, TUniqueFunction<void()> InRelease) : ReleaseThread(InReleaseThread), Release(MoveTemp(InRelease)) {}
	
	EReleaseThread ReleaseThread;
	TUniqueFunction<void()> Release;
};

FWaterInputRegistration::FWaterInputRegistration(EReleaseThread ReleaseThread, TUniqueFunction<void()> Release)
	: State(MakeUnique<FState>(ReleaseThread, MoveTemp(Release)))
{
}

FWaterInputRegistration::~FWaterInputRegistration()
{
	if ((State->ReleaseThread == EReleaseThread::Game && IsInGameThread()) || (State->ReleaseThread == EReleaseThread::Render && IsInRenderingThread()))
	{
		State->Release();
	}
	else if (State->ReleaseThread == EReleaseThread::Game)
	{
		AsyncTask(ENamedThreads::GameThread, [ReleaseState = MoveTemp(State)]() { ReleaseState->Release(); });
	}
	else
	{
		ENQUEUE_RENDER_COMMAND(ReleaseWaterInput)([ReleaseState = MoveTemp(State)](FRHICommandListImmediate&) { ReleaseState->Release(); });
	}
}

FWaterInputHandle FWaterInputsProxy::RegisterInput(TSharedRef<FWaterInputProxy> Input, uint64 SortOrder)
{
	check(IsInRenderingThread());
	if (!ensureMsgf(InputConsumptionDepth == 0, TEXT("Cannot register water inputs while input lists are in use.")))
	{
		return nullptr;
	}

	const uint64 Id = NextRegistrationId++;
	check(Id != 0);

	RegisteredInputs.Add({Id, SortOrder, MoveTemp(Input)});
	bInputListsDirty = true;

	return FWaterInputHandle(new FWaterInputRegistration(FWaterInputRegistration::EReleaseThread::Render, [Inputs = AsShared(), Id]() { Inputs->UnregisterInput(Id); }));
}

void FWaterInputsProxy::UnregisterInput(uint64 Id)
{
	check(IsInRenderingThread());
	if (InputConsumptionDepth != 0)
	{
		PendingRemovals.Add(Id);
		return;
	}

	RegisteredInputs.RemoveAll([Id](const FRegisteredInput& Entry) { return Entry.Id == Id; });
	bInputListsDirty = true;
}

void FWaterInputsProxy::BeginInputConsumption()
{
	check(IsInRenderingThread());
	SortInputs();
	++InputConsumptionDepth;
}

void FWaterInputsProxy::EndInputConsumption()
{
	check(IsInRenderingThread() && InputConsumptionDepth > 0);
	if (--InputConsumptionDepth == 0 && !PendingRemovals.IsEmpty())
	{
		RegisteredInputs.RemoveAll([this](const FRegisteredInput& Entry) { return PendingRemovals.Contains(Entry.Id); });
		PendingRemovals.Reset();
		bInputListsDirty = true;
	}
}
