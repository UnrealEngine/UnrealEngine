// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTestScriptCore.TestDangerousTypePassing.gen.h"
#include "VerseTestScriptCore.TestDangerousTypePassing.gen.ipp"

namespace verse {

bool TestDangerousTypePassing::IsAMostDangerousNull(verse::type T) { return T.IsNullUnsafeDoNotUse(); }

}
