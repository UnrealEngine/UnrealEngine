// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "interfaces/ToolMode.h"

namespace BuildPatchTool
{
	class FMockToolMode
		: public IToolMode
	{
	public:

		virtual ~FMockToolMode() {}

		MOCK_METHOD0(Execute, EReturnCode());
	};
}
