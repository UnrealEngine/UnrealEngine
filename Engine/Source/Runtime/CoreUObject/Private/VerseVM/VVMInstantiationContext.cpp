// Copyright Epic Games, Inc. All Rights Reserved.
#include "VerseVM/VVMInstantiationContext.h"

namespace Verse
{
FInstantiationContext& FInstantiationScope::GetMutable()
{
#if WITH_VERSE_BPVM
	static constinit FInstantiationContext Context;
#else
	// VerseVM runs Verse on several threads at once, so each thread needs its own context.
	static constinit thread_local FInstantiationContext Context;
#endif
	return Context;
}
} // namespace Verse
