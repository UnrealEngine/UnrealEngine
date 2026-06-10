// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SolBuildDiagnostic.h"

namespace uLang { struct SGlitch; }

namespace SolBuildDiagnosticUtils
{
	FSolDiagnostic MakeSolDiagnosticFromGlitch(const uLang::SGlitch& Glitch);
}