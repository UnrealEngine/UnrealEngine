// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseRenewableContentScope.h"

#include "VerseContentScope.h"

namespace Verse
{
	const TSharedRef<verse::FContentScope>& FRenewableContentScope::Get(const UObject* Outer)
	{
		if (!Scope.IsSet() || !Scope.GetValue()->ShouldExecuteCodeWithThisScope())
		{
			Scope.Emplace(verse::MakeContentScope(Outer));
		}
		return Scope.GetValue();
	}
}
