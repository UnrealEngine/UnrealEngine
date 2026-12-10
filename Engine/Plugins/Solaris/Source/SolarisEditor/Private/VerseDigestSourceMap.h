// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AutoRTFM.h"
#include "uLang/Common/Text/UTF8String.h"

/// A private (unfiltered) digest or asset manifest that the definitions of a filtered digest are mapped to.
struct FVerseDigestSourceMapSource
{
	/// Relative (to the directory containing the source map) path of the source.
	FString Path;
	/// Full text of the source.
	uLang::CUTF8String Text;
	/// Verse path of the original package.
	uLang::CUTF8String VersePath;
};

/// Converts a zero-based byte column on a zero-based row of a text into the UTF-16 column that source maps use
AUTORTFM_DISABLE uint32 ConvertToUTF16Column(const uLang::CUTF8StringView& Text, const uint32 Row, const uint32 ByteColumn);

/**
 * Generates a source map (see: https://tc39.es/ecma426/#sec-intro) that maps each definition in a filtered digest to
 * the same definition in each of the sources it was generated from.
 * Definitions are matched via Verse path.
 *
 * @param GeneratedFileName  File name of the filtered digest, relative to the directory of the source map.
 * @param GeneratedText      Full source text of the filtered digest.
 * @param GeneratedVersePath Verse path that the top level of the filtered digest is relative to.
 * @param Sources            The private digests and asset manifests to map to.
 * @param OutSourceMap       The source map as pretty-printed JSON. Empty if no source map was generated.
 * @return True if a source map was generated, false if a digest could not be parsed, no definitions could be mapped, or the source map could not be serialized.
 */
AUTORTFM_DISABLE bool GenerateVerseDigestSourceMap(const FString& GeneratedFileName, const uLang::CUTF8String& GeneratedText, const uLang::CUTF8String& GeneratedVersePath, const TArray<FVerseDigestSourceMapSource>& Sources, FString& OutSourceMap);
