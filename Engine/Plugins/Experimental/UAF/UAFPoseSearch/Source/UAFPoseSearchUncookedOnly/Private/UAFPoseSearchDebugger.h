// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PoseSearchDebuggerTrackCreator.h"

namespace UE::PoseSearch
{

#if WITH_ENGINE
class FUAFDebuggerTrackCreator : public FDebuggerTrackCreator
{
private:
	virtual FName GetTargetTypeNameInternal() const override;
};
#endif // WITH_ENGINE

}