// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Listenable.h"
#include "VerseEvent.h"
#include "VerseProxyListenable.generated.h"

namespace verse
{

class cancelable;
class event;
class listenable;
class proxy_listenable;

UCLASS(MinimalAPI, Verse = (name = "proxy_listenable", module = "Verse"))
class proxy_listenable : public UObject VINTERFACES(verse::Ilistenable)
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<TInterfaceInstance<verse::listenable>> Inner{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

	// proxy_listenable implements Subscribe in Verse (it forwards to Inner), but Isubscribable::Subscribe -
	// reached transitively through Ilistenable - is pure virtual, so a definition is needed here for the
	// class to be instantiable. Verse dispatch never routes through this.
	virtual TInterfaceInstance<verse::cancelable> Subscribe(TVerseFunction<void(FVerseValue const&)> Callback) override
	{
		checkNoEntry();
		return TInterfaceInstance<verse::cancelable>(EDefaultConstructNonNullPtr::UnsafeDoNotUse);
	}
};

namespace Verse
{
VERSE_API TNonNullPtr<verse::proxy_listenable> MakeProxyListenable(TInterfaceInstance<verse::listenable> L);
} // namespace Verse


} // namespace verse
