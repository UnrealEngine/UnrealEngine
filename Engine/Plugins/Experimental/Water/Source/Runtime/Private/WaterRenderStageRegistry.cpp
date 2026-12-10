// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WaterRenderStageRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

FWaterStageRegistrationHandle FWaterRenderStageRegistry::GenerateHandle()
{
	static std::atomic<uint64> NextId{ 1 };
	const uint64 Id = NextId.fetch_add(1, std::memory_order_relaxed);
	checkf(Id != 0, TEXT("Water stage registration handles exhausted."));
	return FWaterStageRegistrationHandle(Id);
}

FWaterStageRegistrationHandle FWaterRenderStageRegistry::Register(TUniquePtr<IWaterRenderStage> Implementation)
{
	const FWaterStageRegistrationHandle Handle = GenerateHandle();
	RegisterWithHandle(Handle, MoveTemp(Implementation));
	return Handle;
}

void FWaterRenderStageRegistry::RegisterWithHandle(FWaterStageRegistrationHandle Handle, TUniquePtr<IWaterRenderStage> Implementation)
{
	check(Handle.IsValid() && Implementation);

	const FWaterStageTypeId TypeId = Implementation->GetTypeId();
	const int32 Order = Implementation->GetOrder();
	const bool bTypeInUse = Stages.ContainsByPredicate([TypeId](const FStage& Stage)
	{
		return Stage.TypeId == TypeId;
	});

	if (!ensureMsgf(!bTypeInUse, TEXT("Water stage registration failed: stage type %s is already registered in this scene."), TypeId.GetName()))
	{
		return;
	}

	Stages.Add({ Handle, TypeId, Order, MoveTemp(Implementation) });
	Stages.StableSort([](const FStage& A, const FStage& B)
	{
		return A.Order < B.Order;
	});
}

void FWaterRenderStageRegistry::Unregister(FWaterStageRegistrationHandle Handle)
{
	Stages.RemoveAll([Handle](const FStage& Stage)
	{
		return Stage.Handle == Handle;
	});
}

TConstArrayView<FWaterRenderStageRegistry::FStage> FWaterRenderStageRegistry::GetAllRegisteredStages() const
{
	return Stages;
}

IWaterRenderStage* FWaterRenderStageRegistry::Find(FWaterStageTypeId TypeId) const
{
	const FStage* Stage = Stages.FindByPredicate([TypeId](const FStage& Entry)
	{
		return Entry.TypeId == TypeId;
	});

	return Stage ? Stage->Implementation.Get() : nullptr;
}
