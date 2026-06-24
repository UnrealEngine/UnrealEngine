// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstrumentedFunctionMap.h"

#include "llvm/IR/Function.h"
#include "llvm/IR/Module.h"

namespace llvm::AutoRTFM {

#define Check(Condition) if (LLVM_UNLIKELY(bChecksEnabled) && LLVM_UNLIKELY(!(Condition))) { llvm::errs() << __FILE__ << ":" << __LINE__ << ": Check '" << #Condition << "' failed!\n"; llvm::errs().flush(); abort(); }

InstrumentedFunctionMap::InstrumentedFunctionMap(bool bChecksEnabled)
	: bChecksEnabled{bChecksEnabled}
{}

void InstrumentedFunctionMap::SetFunctionInfo(Function* const F, const FunctionInfo Info)
{
	[[maybe_unused]] const bool Inserted = Functions.try_emplace(F, Info).second;
	Check(Inserted);
}

void InstrumentedFunctionMap::AddInstrumentedClone(Function* const Open, Function* const Clone)
{
	SetFunctionInfo(Open, {FunctionKind::Original, Clone});
	SetFunctionInfo(Clone, {FunctionKind::InstrumentedClone, Open});
}

void InstrumentedFunctionMap::AddTrampoline(Function* const Open, Function* const Trampoline)
{
	SetFunctionInfo(Open, {FunctionKind::Original, Trampoline});
	SetFunctionInfo(Trampoline, {FunctionKind::UninstrumentedClosed, Open});
}

void InstrumentedFunctionMap::AddExternalMapping(Function* const Open, Function* const Closed)
{
	if (Open == Closed)
	{
		SetFunctionInfo(Open, {FunctionKind::SelfMapped, Open});
	}
	else
	{
		SetFunctionInfo(Open, {FunctionKind::Original, Closed});
		SetFunctionInfo(Closed, {FunctionKind::UninstrumentedClosed, Open});
	}
}

void InstrumentedFunctionMap::EraseFunction(Function* const F)
{
	auto Iter = Functions.find(F);
	if (Iter != Functions.end())
	{
		Function* const Counterpart = Iter->second.Counterpart;
		Functions.erase(Iter);
		if (Counterpart != F)
		{
			Functions.erase(Counterpart);
		}
	}
}

Function* InstrumentedFunctionMap::MapOpenToClosed(const Function* F) const
{
	auto Iter = Functions.find(F);
	if (Iter == Functions.end())
	{
		return nullptr;
	}

	// Original and SelfMapped are the open-side keys; their Counterpart is the
	// closed variant (or, for SelfMapped, the function itself).
	switch (Iter->second.Kind)
	{
		case FunctionKind::Original:
		case FunctionKind::SelfMapped:
			return Iter->second.Counterpart;
		default:
			return nullptr;
	}
}

Function* InstrumentedFunctionMap::MapClosedToOpen(const Function* F) const
{
	auto Iter = Functions.find(F);
	if (Iter == Functions.end())
	{
		return nullptr;
	}

	// InstrumentedClone, UninstrumentedClosed and SelfMapped are the closed-side
	// keys; their Counterpart is the original (or, for SelfMapped, itself).
	switch (Iter->second.Kind)
	{
		case FunctionKind::InstrumentedClone:
		case FunctionKind::UninstrumentedClosed:
		case FunctionKind::SelfMapped:
			return Iter->second.Counterpart;
		default:
			return nullptr;
	}
}

bool InstrumentedFunctionMap::IsInstrumentedClone(const Function* F) const
{
	auto Iter = Functions.find(F);
	return Iter != Functions.end() && Iter->second.Kind == FunctionKind::InstrumentedClone;
}

bool InstrumentedFunctionMap::IsClosedFunction(const Function* F) const
{
	return MapClosedToOpen(F) != nullptr;
}

SmallVector<Function*, 16> InstrumentedFunctionMap::GatherInstrumentedClones(Module& M) const
{
	SmallVector<Function*, 16> Clones;
	for (Function& F : M.functions())
	{
		if (IsInstrumentedClone(&F))
		{
			Clones.push_back(&F);
		}
	}
	return Clones;
}

void InstrumentedFunctionMap::Clear()
{
	Functions.clear();
}

} // namespace llvm::AutoRTFM
