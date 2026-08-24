// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

struct FCommonUIEvent;

namespace CommonUISymbolication
{
	// Resolve E.CallstackAddrs (raw return addresses) into E.Callstack (function names).
	// No-op if there are no addresses or Callstack is already populated. Leading frames
	// that belong to the event logger/capture machinery are trimmed for readable output.
	void SymbolicateInPlace(FCommonUIEvent& E);
}
