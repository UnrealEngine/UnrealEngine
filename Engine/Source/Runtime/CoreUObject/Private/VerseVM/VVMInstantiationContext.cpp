// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
