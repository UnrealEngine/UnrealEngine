// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cadence/CadenceVisualDebugger.h"
#include "Components/ChaosVDSolverDataComponent.h"
#include "UObject/ObjectMacros.h"

#include "CadenceVDFrameInfoComponent.generated.h"

struct FChaosVDSolverFrameData;

/** The FCadenceVDFrameInfo of the frame CVD shows for one solver data container; FrameInfo stays invalid on a track Cadence does not trace. */
UCLASS()
class UCadenceVDFrameInfoComponent : public UChaosVDSolverDataComponent
{
	GENERATED_BODY()

public:
	virtual void UpdateFromSolverFrameData(const FChaosVDSolverFrameData& InSolverFrameData) override;
	virtual void ClearData() override;

	/** True while the shown frame carries a frame info, which only frames of a Cadence game-thread track do. */
	bool HasFrameInfo() const
	{
		return FrameInfo.HasValidData();
	}

	/** The shown frame's info, as its game-thread frame traced it. */
	UPROPERTY(VisibleAnywhere, Category = "Cadence")
	FCadenceVDFrameInfo FrameInfo;
};
