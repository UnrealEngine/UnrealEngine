// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"

namespace llvm {
class Function;
}

namespace llvm::AutoRTFM {

// InstrumentedFunctionMap:
//
// This structure is used to keep track of the mapping from
// uninstrumented(open) functions to instrumented(closed) functions.
// Additionally, we have a list of 'InstrumentedFunctions' which
// ONLY contains the functions that we've actually applied our
// transformation pass to.
//
// Some caveats and special meanings:
// - Sometimes we map a function to itself. The OpenToClosedMap and
//   ClosedToOpenMap will contain a mapping from the function to itself, and the
//   function will NOT be in the InstrumentedFunctions list.
//
// - Functions with the "autortfm_always_open" attribute will create a 'closed'
//   version of the function which acts as a pure calling-convention trampoline to
//   the 'open' function.  Mode effects (sanitizer suspend/resume, maybe_throw) are
//   encoded as autortfm_begin_mode / autortfm_end_mode markers directly in the open
//   function body by EmitModeMarkers(), so they survive inlining without needing
//   special trampoline logic.
//
// - Functions with the "noautortfm" will not have a closed function generated.
//
class InstrumentedFunctionMap
{
public:
	InstrumentedFunctionMap(bool bChecksEnabled, bool bNoMagicPrefix);

	InstrumentedFunctionMap(const InstrumentedFunctionMap&) = delete;
	void operator=(const InstrumentedFunctionMap&) = delete;

	// Insert a mapping from OriginalFunction to InstrumentedFunction, where
	// InstrumentedFunction is a function we've applied our transformation
	// pass to.
	void InsertInstrumented(Function* OriginalFunction, Function* InstrumentedFunction);

	// Insert a mapping from OriginalFunction to ExplicitFunction, where
	// ExplicitFunction is a function we have NOT applied our transformation
	// pass to, so we don't insert it into the InstrumentedFunctions list
	void InsertExplicit(Function* OriginalFunction, Function* ExplicitFunction);

	// Insert a mapping from OriginalFunction to itself. It is not
	// inserted into the InstrumentedFunctions list
	void InsertSelf(Function* OriginalFunction);

	// Erase the existence of a function and any
	// other entries that map to it.
	void EraseFunction(Function* FunctionToErase);

	const DenseSet<Function*>& GetInstrumentedFunctions() const { return InstrumentedFunctions; }
	const DenseMap<Function*, Function*>& GetOpenToClosedMap() const { return OpenToClosedMap; }
	const DenseMap<Function*, Function*>& GetClosedToOpenMap() const { return ClosedToOpenMap; }

	Function* MapClosedToOpen(const Function* F) const;

	Function* MapOpenToClosed(const Function* F) const;

	bool IsInstrumented(const Function* F) const;

	bool DoesNotNeedGlobalRegister(const Function* F) const;

	void SkipICFDefeating(Function* const F);

	bool ShouldNotDefeatICF(const Function* const F) const;

	void Clear();

private:
	const bool bChecksEnabled;
	const bool bNoMagicPrefix;
	DenseSet<Function*> InstrumentedFunctions;
	DenseMap<Function*, Function*> OpenToClosedMap;
	DenseMap<Function*, Function*> ClosedToOpenMap;
	DenseSet<Function*> OpenSkipsGlobalRegister;
	DenseSet<Function*> DoNoDefeatICFFunctions;

	// By default we have to inject a function call to store the lookup between
	// an open -> closed function into a global constructor present in each
	// module we've compiled with AutoRTFM enabled. This is costly though! Not
	// just the cost of injecting the lookup in runtime performance, but also
	// for executable size. So we try our best to skip this global registering
	// within this function.
	void TrySkipGlobalRegister(Function* const Open);
};

} // namespace llvm::AutoRTFM

