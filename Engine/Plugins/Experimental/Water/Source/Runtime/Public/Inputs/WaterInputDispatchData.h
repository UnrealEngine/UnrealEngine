// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "WaterStageType.h"
#include "Misc/AssertionMacros.h"

/** Borrowed dispatch data. Each stage defines one concrete payload type with an FStageType alias naming its owner.
 *  External stages define their payload alongside their inputs; no scene or atlas internals are required.
 *  Inputs must declare RDG dependencies for their passes and must not retain the payload or its graph resources. */
struct FWaterInputDispatchData
{
	FWaterStageTypeId GetStageType() const { return StageType; }

	/** The stage owner guarantees the concrete payload type; this check verifies its owning stage type. */
	template <typename DispatchType>
	const DispatchType& Get() const
	{
		check(StageType == GetWaterStageTypeId<typename DispatchType::FStageType>());
		return static_cast<const DispatchType&>(*this);
	}

protected:
	explicit FWaterInputDispatchData(FWaterStageTypeId InStageType) : StageType(InStageType) {}

	~FWaterInputDispatchData() = default;

private:
	FWaterStageTypeId StageType;
};
