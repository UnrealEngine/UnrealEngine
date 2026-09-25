// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/CheckScope.h"
#include "Containers/StringConv.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CString.h"

FCheckScope::FCheckScope(const ANSICHAR* ExpectedMsg)
{
#if DO_CHECK || DO_GUARD_SLOW || DO_ENSURE
	OldHandler = UE::Assert::SetAssertHandler([this, ExpectedMsg](const UE::Assert::FAssertHandlerArgs& Args) -> bool
	{
		if (!ExpectedMsg ||
			FCStringAnsi::Strstr(Args.Expression, ExpectedMsg) ||
			FCString::Strstr(Args.Message, StringCast<TCHAR>(ExpectedMsg).Get()))
		{
			++Count;
		}
		return true;
	});
#endif
}

FCheckScope::FCheckScope()
	: FCheckScope(nullptr)
{
}

FCheckScope::~FCheckScope()
{
#if DO_CHECK || DO_GUARD_SLOW || DO_ENSURE
	UE::Assert::SetAssertHandler(MoveTemp(OldHandler));
#endif
}

int32 FCheckScope::GetCount()
{
	return Count;
}
