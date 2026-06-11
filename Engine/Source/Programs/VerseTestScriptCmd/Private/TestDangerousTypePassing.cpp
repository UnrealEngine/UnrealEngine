// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTestScriptCmd.TestDangerousTypePassing.gen.h"
#include "VerseTestScriptCmd.TestDangerousTypePassing.gen.ipp"

namespace verse {

bool TestDangerousTypePassing::IsAMostDangerousNull(verse::type T) { return T.IsNullUnsafeDoNotUse(); }

}
