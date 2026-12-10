// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/TextRange.h"
#include "uLang/Common/Text/UTF8String.h"

namespace uLang
{
class IFileSystem;

namespace DigestUtils
{
/// File extension appended to a filtered digest's file path to get the path of its source map.
inline constexpr const char* DigestSourceMapExt = ".map";

/// A parsed source map (revision 3) for a filtered digest. Positions are zero-based, with columns in UTF-16 code units.
class CDigestSourceMap
{
public:
    struct SMapping
    {
        STextPosition _Generated;
        int32_t _SourceIndex = -1;
        STextPosition _Original;
    };

    /// Parses a source map from its JSON text.
    ULANGDIGESTS_API bool Parse(const CUTF8StringView& Json);

    const CUTF8String& GetFile() const { return _File; }
    const TArray<CUTF8String>& GetSources() const { return _Sources; }

    /// Finds the position in the generated file that maps to the given position in the given source, preferring an exact match, then the closest mapping on the same line.
    ULANGDIGESTS_API TOptional<STextPosition> FindGeneratedPosition(int32_t SourceIndex, const STextPosition& OriginalPosition) const;

private:
    CUTF8String _File;
    TArray<CUTF8String> _Sources;
    TArray<SMapping> _Mappings;
};

/**
 * Finds the position in a filtered digest that a position in one of the unfiltered digests it was filtered from maps to.
 *
 * @param FileSystem            File system used to read the source map.
 * @param SourceMapPath         Path of the filtered digest's source map.
 * @param FilteredDigestPath    Path of the filtered digest.
 * @param UnfilteredDigestPath  Path of the unfiltered digest, as one of the sources of the source map.
 * @param UnfilteredPosition    Zero-based position in the unfiltered digest, with the column in UTF-16 code units.
 * @return The zero-based position in the filtered digest, or nothing if the source map does not map the position.
 */
ULANGDIGESTS_API TOptional<STextPosition> FindFilteredDigestPosition(IFileSystem& FileSystem, const CUTF8StringView& SourceMapPath, const CUTF8StringView& FilteredDigestPath, const CUTF8StringView& UnfilteredDigestPath, const STextPosition& UnfilteredPosition);
}    // namespace DigestUtils
}    // namespace uLang
