// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseProxyListenable.h"
#include "VerseEvent.h"
#include "VerseVM/VVMNames.h"

namespace verse::Verse
{
	TNonNullPtr<proxy_listenable> MakeProxyListenable(TInterfaceInstance<listenable> L)
	{
		TNonNullPtr<proxy_listenable> NewProxy(NewObject<proxy_listenable>(verse::GetInstantiationOuter(), NAME_None, verse::GetInstantiationFlags()));
		NewProxy->Inner.Init(L, NewProxy);
		return NewProxy;
	}

} // namespace verse::Verse
