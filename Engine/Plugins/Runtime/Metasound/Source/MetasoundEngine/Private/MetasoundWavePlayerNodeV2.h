// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundOperatorInterface.h"
#include "Templates/UniquePtr.h"
#include "HAL/Platform.h"

namespace Metasound
{
	struct FBuildOperatorParams;
	struct FBuildResults;
	
	namespace Nodes::WavePlayerV2
	{
		TUniquePtr<IOperator> CreateOperator(int32 NumChannels, const FBuildOperatorParams& InParams, FBuildResults& OutResults);
	}
}
