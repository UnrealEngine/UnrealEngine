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
	// Finds an absolute source/artifact path embedded in tool output, without filesystem probes.
	bool FindDiagnosticPath(StringView text, u32 from, u32& begin, u32& length);
	// includedFrom distinguishes include-stack context from a primary diagnostic.
	bool ParseDiagnosticSource(StringView text, SourceLocation& location, u32& messageOffset, bool* includedFrom = nullptr);
}
