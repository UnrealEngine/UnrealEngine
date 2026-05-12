// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "VerseVM/VVMCustomAttributeHandler.h"

// Forward declarations
namespace uLang
{
class CExpressionBase;
class CSemanticProgram;
} // namespace uLang

namespace Verse
{
ULANGUE_API TSharedPtr<CAttributeValue> ExtractCustomAttributeInfo(const uLang::CSemanticProgram* SemanticProgram, const uLang::CExpressionBase* Attribute);
} // namespace Verse
