// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstrumentedFunctionMap.h"

#include "llvm/IR/Function.h"
#include "llvm/IR/InstrTypes.h"

namespace llvm::AutoRTFM {

#define Check(Condition) if (LLVM_UNLIKELY(bChecksEnabled) && LLVM_UNLIKELY(!(Condition))) { llvm::errs() << __FILE__ << ":" << __LINE__ << ": Check '" << #Condition << "' failed!\n"; llvm::errs().flush(); abort(); }

InstrumentedFunctionMap::InstrumentedFunctionMap(bool bChecksEnabled, bool bNoMagicPrefix)
	: bChecksEnabled{bChecksEnabled}
	, bNoMagicPrefix{bNoMagicPrefix}
{}

void InstrumentedFunctionMap::InsertInstrumented(Function* OriginalFunction, Function* InstrumentedFunction)
{
	Check(!OpenToClosedMap.contains(OriginalFunction));
	OpenToClosedMap[OriginalFunction] = InstrumentedFunction;

	Check(!ClosedToOpenMap.contains(InstrumentedFunction));
	ClosedToOpenMap[InstrumentedFunction] = OriginalFunction;

	InstrumentedFunctions.insert(InstrumentedFunction);

	TrySkipGlobalRegister(OriginalFunction);
}

void InstrumentedFunctionMap::InsertExplicit(Function* OriginalFunction, Function* ExplicitFunction)
{
	Check(!OpenToClosedMap.contains(OriginalFunction));
	OpenToClosedMap[OriginalFunction] = ExplicitFunction;

	Check(!ClosedToOpenMap.contains(ExplicitFunction));
	ClosedToOpenMap[ExplicitFunction] = OriginalFunction;

	TrySkipGlobalRegister(OriginalFunction);
}

void InstrumentedFunctionMap::InsertSelf(Function* OriginalFunction)
{
	Check(!OpenToClosedMap.contains(OriginalFunction));
	OpenToClosedMap[OriginalFunction] = OriginalFunction;

	Check(!ClosedToOpenMap.contains(OriginalFunction));
	ClosedToOpenMap[OriginalFunction] = OriginalFunction;

	TrySkipGlobalRegister(OriginalFunction);
}

// Erase the existence of a function and any
// other entries that map to it.
void InstrumentedFunctionMap::EraseFunction(Function* FunctionToErase)
{
	InstrumentedFunctions.erase(FunctionToErase);
	OpenSkipsGlobalRegister.erase(FunctionToErase);

	{
		auto iter = OpenToClosedMap.find(FunctionToErase);
		if(iter != OpenToClosedMap.end())
		{
			ClosedToOpenMap.erase(iter->second);
			OpenToClosedMap.erase(iter);
		}
	}

	{
		auto iter = ClosedToOpenMap.find(FunctionToErase);
		if (iter != ClosedToOpenMap.end())
		{
			OpenToClosedMap.erase(iter->second);
			ClosedToOpenMap.erase(iter);
		}
	}
}

Function* InstrumentedFunctionMap::MapClosedToOpen(const Function* F) const
{
	auto iter = ClosedToOpenMap.find(F);
	if(iter != ClosedToOpenMap.end())
	{
		return iter->second;
	}

	return nullptr;
}

Function* InstrumentedFunctionMap::MapOpenToClosed(const Function* F) const
{
	auto iter = OpenToClosedMap.find(F);
	if(iter != OpenToClosedMap.end())
	{
		return iter->second;
	}

	return nullptr;
}

bool InstrumentedFunctionMap::IsInstrumented(const Function* F) const
{
	return InstrumentedFunctions.contains(F);
}

bool InstrumentedFunctionMap::DoesNotNeedGlobalRegister(const Function* F) const
{
	return OpenSkipsGlobalRegister.contains(F);
}

void InstrumentedFunctionMap::SkipICFDefeating(Function* const F)
{
	DoNoDefeatICFFunctions.insert(F);
}

bool InstrumentedFunctionMap::ShouldNotDefeatICF(const Function* const F) const
{
	return IsInstrumented(F) || DoNoDefeatICFFunctions.contains(F);
}

void InstrumentedFunctionMap::Clear()
{
	InstrumentedFunctions.clear();
	OpenToClosedMap.clear();
	ClosedToOpenMap.clear();
	OpenSkipsGlobalRegister.clear();
	DoNoDefeatICFFunctions.clear();
}

void InstrumentedFunctionMap::TrySkipGlobalRegister(Function* const Open)
{
	// First check that we can use magic prefixes and that the function
	// doesn't already have prefix data - in theory some other random LLVM
	// pass could be trying to use the same mechanism as us!
	if (!bNoMagicPrefix && !Open->hasPrefixData())
	{
		// Weak functions can be compiled in modules that have AutoRTFM
		// enabled, and those without. And during linking only one of the
		// definitions survives. Thus it is not safe to skip doing the
		// register. We can only skip this for symbols that are internal
		// to the linkage unit - the linker will mess up our prefix data
		// for shared objects in particular (#jira SOL-9010).
		if (!Open->isWeakForLinker() && Open->isDSOLocal())
		{
			OpenSkipsGlobalRegister.insert(Open);
			return;
		}
	}

	// Otherwise lets go through the users of the function, if they are all
	// calls then we don't need the global register either (it isn't being
	// used as a vfunc / func pointer). We can skip doing the register for
	// private and internal linkage symbols because we know that they are
	// only for our module, and so if we aren't taking their addresses then
	// we cannot need to do the lookup.
	if (Open->hasPrivateLinkage() || Open->hasInternalLinkage())
	{
		for (User* const U : Open->users())
		{
			CallBase* const Call = dyn_cast<CallBase>(U);

			// If we don't have a call, bail cause the address might be taken.
			if (!Call)
			{
				return;
			}

			// If we have a call where the called function isn't us, it means
			// the address of our function is being taken so bail.
			if (Call->getCalledFunction() != Open)
			{
				return;
			}

			// Keep going through the users...
		}

		OpenSkipsGlobalRegister.insert(Open);
		return;
	}
}

} // namespace llvm::AutoRTFM

