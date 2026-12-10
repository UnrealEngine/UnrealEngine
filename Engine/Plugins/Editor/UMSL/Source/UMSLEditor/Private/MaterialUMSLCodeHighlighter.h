// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FHLSLSyntaxHighlighterMarshaller;

namespace UE::MaterialEditor
{

/** Creates the syntax highlighter of the UMSL code of UMSL expressions, shown on their nodes and in their code views. */
TSharedRef<FHLSLSyntaxHighlighterMarshaller> CreateUMSLCodeHighlighter();

/**
 * Code with '\n' line breaks. A text box joins its lines with the line terminator of the platform, e.g. "\r\n", so its
 * text differs from the code it was given even when nothing was edited: compare and apply normalized code.
 */
FString NormalizeCodeLineBreaks(FString Code);

} // namespace UE::MaterialEditor
