// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"

namespace llvm {
class Function;
class Module;
}

namespace llvm::AutoRTFM {

// InstrumentedFunctionMap:
//
// The InstrumentationPass clones every transactional ("enable" mode) function
// into a closed (`__RTFM.`-prefixed) variant, and pairs other functions with a
// pre-formed closed variant. This class records that open <-> closed pairing
// and classifies each participating function by the role the pass gave it.
//
// The classification is NOT the same as the function's `autortfm` mode
// attribute (see Utils.h's GetStampedMode). The mode attribute is set by the Clang
// frontend and describes the *original* function (enable / disable / open /
// internal). The role recorded here describes what the *pass produced*, which
// the mode attribute cannot express - most importantly, an open function, its
// instrumented closed clone, and an open-mode trampoline all carry the mode
// attribute `enable` (the trampoline is stamped enable in CloneFunctions), so
// the mode alone cannot tell them apart. That distinction is exactly what this
// class captures, and it is why IsInstrumentedClone() cannot be replaced by a
// mode query.
//
// Functions reached by neither cloning nor an external mapping (disable- and
// internal-mode functions, global ctors/dtors, atexit-only functions, etc.)
// simply do not appear in the map; the queries below return null / false for
// them.
class InstrumentedFunctionMap
{
public:
	explicit InstrumentedFunctionMap(bool bChecksEnabled);

	InstrumentedFunctionMap(const InstrumentedFunctionMap&) = delete;
	void operator=(const InstrumentedFunctionMap&) = delete;

	// Record an enable-mode function Open that was cloned into an instrumented
	// closed variant Clone (whose body we transform).
	void AddInstrumentedClone(Function* Open, Function* Clone);

	// Record Open paired with a closed variant that is not cloned from Open by this TU.
	// This covers an open-mode trampoline, a closed function named by an external
	// mapping, and a closed clone that another translation unit clones while
	// this one only declares it. Passing the same function as both Open and
	// Closed records it as its own closed variant, resolving to itself in both
	// directions.
	void AddUninstrumentedMapping(Function* Open, Function* Closed);

	// Record a closed variant whose open function is no longer in the module,
	// which happens once the optimizer has deleted an open function that every
	// caller inlined. Such a closed variant still runs in closed context, so the
	// role queries below answer for it, but MapClosedToOpen returns null.
	void AddUnpairedClosed(Function* Closed, bool bInstrumented);

	// Erase a function (and its counterpart's reverse entry) from the map. Used
	// when a function is deleted from the module.
	void EraseFunction(Function* F);

	// Returns the closed variant of an open function (its instrumented clone,
	// trampoline, external closed, or - for a self-mapped function - itself), or
	// null if F has no closed variant.
	Function* MapOpenToClosed(const Function* F) const;

	// Returns the original function for a closed variant (clone, trampoline,
	// external closed, or - for a self-mapped function - itself), or null if F
	// is not a closed function or is an unpaired one.
	Function* MapClosedToOpen(const Function* F) const;

	// Returns true if F is a `__RTFM.` clone whose body the pass instrumented.
	// This is the only role whose body was transformed; it is deliberately
	// narrower than IsClosedFunction (which also matches trampolines and
	// external closeds).
	bool IsInstrumentedClone(const Function* F) const;

	// Returns true if F is any closed function (instrumented clone, trampoline,
	// external closed, or self-mapped), whether or not it is paired.
	bool IsClosedFunction(const Function* F) const;

	// Returns true if F already participates in the pairing, on either side.
	bool Contains(const Function* F) const;

	// Returns every instrumented clone in module declaration order. Iterating
	// the module (rather than the map) gives a deterministic order and keeps
	// callers safe when the loop body adds runtime-function declarations to M.
	SmallVector<Function*, 16> GatherInstrumentedClones(Module& M) const;

	void Clear();

private:
	// The role the pass gave a function. See the class comment for why this is
	// distinct from the function's `autortfm` mode attribute.
	enum class FunctionKind
	{
		// An original (frontend-authored) function that owns a closed
		// counterpart: enable mode -> an InstrumentedClone, open mode -> an
		// (UninstrumentedClosed) trampoline, external map -> the supplied closed.
		Original,

		// A `__RTFM.` clone whose body we instrumented. Counterpart is its
		// Original, or null once that has been deleted.
		InstrumentedClone,

		// A closed function we did NOT instrument: an open-mode trampoline, an
		// external-mapping-supplied closed, or one that another translation unit
		// clones and this one only declares. Counterpart is its Original, or
		// null once that has been deleted.
		UninstrumentedClosed,

		// An external mapping whose open and closed names are identical: the
		// function is its own closed variant, so it is simultaneously an open-
		// and closed-side key. Counterpart is the function itself.
		SelfMapped,
	};

	struct FunctionInfo
	{
		FunctionKind Kind;
		Function* Counterpart;
	};

	// Records F's role and counterpart, asserting (when checks are enabled) that
	// F has no existing, conflicting entry. A single map keyed by both sides
	// cannot represent a function that is simultaneously an open- and
	// closed-side key; this guards that case rather than silently dropping a
	// direction.
	void SetFunctionInfo(Function* F, FunctionInfo Info);

	const bool bChecksEnabled;

	// Open <-> closed pairing, keyed by both sides; the mutators keep both
	// directional entries in sync.
	DenseMap<Function*, FunctionInfo> Functions;
};

} // namespace llvm::AutoRTFM
