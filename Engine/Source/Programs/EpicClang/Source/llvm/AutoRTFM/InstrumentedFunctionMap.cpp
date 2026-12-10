// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

void InstrumentedFunctionMap::AddUninstrumentedMapping(Function* const Open, Function* const Closed)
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

void InstrumentedFunctionMap::AddUnpairedClosed(Function* const Closed, const bool bInstrumented)
{
	SetFunctionInfo(Closed, {bInstrumented ? FunctionKind::InstrumentedClone : FunctionKind::UninstrumentedClosed, nullptr});
}

void InstrumentedFunctionMap::EraseFunction(Function* const F)
{
	auto Iter = Functions.find(F);
	if (Iter != Functions.end())
	{
		Function* const Counterpart = Iter->second.Counterpart;
		Functions.erase(Iter);
		if (Counterpart && Counterpart != F)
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
	auto Iter = Functions.find(F);
	if (Iter == Functions.end())
	{
		return false;
	}

	switch (Iter->second.Kind)
	{
		case FunctionKind::InstrumentedClone:
		case FunctionKind::UninstrumentedClosed:
		case FunctionKind::SelfMapped:
			return true;
		default:
			return false;
	}
}

bool InstrumentedFunctionMap::Contains(const Function* F) const
{
	return Functions.contains(F);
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
