// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "UbaStringBuffer.h"
#include "UbaVector.h"

namespace uba
{
	struct SessionInfoField { TString name, value; };
	// Adapter for today's agent descriptions. Unknown fragments remain Details.
	void ParseSessionInfo(StringView text, Vector<SessionInfoField>& fields);
}
