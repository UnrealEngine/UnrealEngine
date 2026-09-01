// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "UbaStringBuffer.h"

namespace uba
{
	struct SourceLocation
	{
		TString path;
		u32 line = 0, column = 0; // One-based; zero means unspecified.
	};
	bool IsSourceFilePath(StringView path);
	bool ParseDiagnosticSource(StringView text, SourceLocation& location, u32& messageOffset);
}
