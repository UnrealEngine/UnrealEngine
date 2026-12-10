// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptCore.gen.h"

namespace verse {
FVerseRational VerseTestScriptCmd::UseRational(FVerseRational X)
{
    return FVerseRational{X.Numerator + 1, X.Denominator};
}
}
