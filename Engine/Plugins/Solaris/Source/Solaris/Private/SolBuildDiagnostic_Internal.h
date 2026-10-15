// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SolBuildDiagnostic.h"

namespace uLang { struct SGlitch; }

namespace SolBuildDiagnosticUtils
{
	AUTORTFM_DISABLE FSolDiagnostic MakeSolDiagnosticFromGlitch(const uLang::SGlitch& Glitch);
}