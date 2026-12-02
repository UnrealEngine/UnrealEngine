// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTestScriptCore.gen.h"

namespace verse {
FVerseRational VerseTestScriptCmd::UseRational(FVerseRational X)
{
    return FVerseRational{X.Numerator + 1, X.Denominator};
}
}
