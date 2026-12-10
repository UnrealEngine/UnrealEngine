// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "uLang/Digests/DigestSourceMap.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/Unicode.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/JSON/JSON.h"
#include "uLang/SourceProject/IFileSystem.h"

namespace uLang
{
namespace DigestUtils
{
namespace
{
int32_t DecodeBase64Digit(UTF8Char Char)
{
    if (Char >= 'A' && Char <= 'Z') { return Char - 'A'; }
    if (Char >= 'a' && Char <= 'z') { return Char - 'a' + 26; }
    if (Char >= '0' && Char <= '9') { return Char - '0' + 52; }
    if (Char == '+') { return 62; }
    if (Char == '/') { return 63; }
    return -1;
}

bool DecodeBase64VLQ(const UTF8Char*& Ch, const UTF8Char* End, int32_t& OutValue)
{
    uint32_t Result = 0;
    uint32_t Shift = 0;
    for (;;)
    {
        if (Ch == End || Shift > 30)
        {
            return false;
        }
        const int32_t Digit = DecodeBase64Digit(*Ch++);
        if (Digit < 0)
        {
            return false;
        }
        Result |= static_cast<uint32_t>(Digit & 31) << Shift;
        Shift += 5;
        if (!(Digit & 32))
        {
            break;
        }
    }
    const bool bNegative = (Result & 1u) != 0;
    const int32_t Magnitude = static_cast<int32_t>(Result >> 1);
    OutValue = bNegative ? -Magnitude : Magnitude;
    return true;
}

/// Makes Path absolute against the source map's directory and removes `.` and `x/..` segments, e.g. D:/P/Digests/Filtered/../Private/X.digest.verse becomes D:/P/Digests/Private/X.digest.verse.
CUTF8String ResolveSourceMapPath(const CUTF8StringView& SourceMapDirectory, const CUTF8StringView& Path)
{
    const CUTF8String CombinedPath = FilePathUtils::NormalizePath(FilePathUtils::ConvertRelativePathToFull(Path, SourceMapDirectory));
    const CUTF8StringView CombinedView = CombinedPath.ToStringView();

    TArray<CUTF8StringView> Parts;
    const UTF8Char* PartBegin = CombinedView._Begin;
    for (const UTF8Char* Ch = CombinedView._Begin; ; ++Ch)
    {
        if (Ch == CombinedView._End || *Ch == '/')
        {
            const CUTF8StringView Part(PartBegin, Ch);
            if (Part == ".." && !Parts.IsEmpty() && Parts.Last() != "..")
            {
                Parts.Pop();
            }
            else if (Part != "." && (Part.IsFilled() || Parts.IsEmpty()))
            {
                Parts.Add(Part);
            }
            if (Ch == CombinedView._End)
            {
                break;
            }
            PartBegin = Ch + 1;
        }
    }

    CUTF8StringBuilder Builder;
    for (int32_t Index = 0; Index < Parts.Num(); ++Index)
    {
        if (Index > 0)
        {
            Builder.Append('/');
        }
        Builder.Append(Parts[Index]);
    }
    return Builder.MoveToString();
}

bool ArePathsEqual(const CUTF8StringView& Lhs, const CUTF8StringView& Rhs)
{
    if (Lhs.ByteLen() != Rhs.ByteLen())
    {
        return false;
    }
    for (int32_t Index = 0; Index < Lhs.ByteLen(); ++Index)
    {
        if (CUnicode::ToLower_ASCII(Lhs[Index]) != CUnicode::ToLower_ASCII(Rhs[Index]))
        {
            return false;
        }
    }
    return true;
}
}    // namespace

bool CDigestSourceMap::Parse(const CUTF8StringView& Json)
{
    _File.Reset();
    _Sources.Empty();
    _Mappings.Empty();

    JSONAllocator Allocator;
    JSONMemoryPoolAllocator MemoryPoolAllocator(RAPIDJSON_ALLOCATOR_DEFAULT_CHUNK_CAPACITY, &Allocator);
    const size_t StackCapacity = 1024;
    JSONDocument Document(&MemoryPoolAllocator, StackCapacity, &Allocator);
    Document.Parse(reinterpret_cast<const char*>(Json._Begin), Json.ByteLen());
    if (Document.HasParseError() || !Document.IsObject())
    {
        return false;
    }
    int Version = 0;
    if (!FromJSON(Document, "version", &Version, true) || Version != 3)
    {
        return false;
    }
    CUTF8String Mappings;
    if (!FromJSON(Document, "file", &_File, false)
        || !FromJSON(Document, "sources", &_Sources, true)
        || !FromJSON(Document, "mappings", &Mappings, true))
    {
        return false;
    }

    const CUTF8StringView MappingsView = Mappings.ToStringView();
    const UTF8Char* Ch = MappingsView._Begin;
    const UTF8Char* End = MappingsView._End;
    uint32_t GeneratedLine = 0;
    int32_t GeneratedColumn = 0;
    int32_t SourceIndex = 0;
    int32_t OriginalLine = 0;
    int32_t OriginalColumn = 0;
    int32_t NameIndex = 0;
    while (Ch != End)
    {
        if (*Ch == ';')
        {
            ++GeneratedLine;
            GeneratedColumn = 0;
            ++Ch;
            continue;
        }
        if (*Ch == ',')
        {
            ++Ch;
            continue;
        }

        int32_t Fields[5];
        int32_t NumFields = 0;
        while (Ch != End && *Ch != ',' && *Ch != ';')
        {
            if (NumFields == 5 || !DecodeBase64VLQ(Ch, End, Fields[NumFields]))
            {
                return false;
            }
            ++NumFields;
        }
        if (NumFields != 1 && NumFields != 4 && NumFields != 5)
        {
            return false;
        }
        GeneratedColumn += Fields[0];
        if (NumFields >= 4)
        {
            SourceIndex += Fields[1];
            OriginalLine += Fields[2];
            OriginalColumn += Fields[3];
            if (NumFields == 5)
            {
                NameIndex += Fields[4];
            }
            if (GeneratedColumn < 0 || SourceIndex < 0 || SourceIndex >= _Sources.Num() || OriginalLine < 0 || OriginalColumn < 0)
            {
                return false;
            }
            _Mappings.Add(SMapping{
                ._Generated = STextPosition{._Row = GeneratedLine, ._Column = static_cast<uint32_t>(GeneratedColumn)},
                ._SourceIndex = SourceIndex,
                ._Original = STextPosition{._Row = static_cast<uint32_t>(OriginalLine), ._Column = static_cast<uint32_t>(OriginalColumn)}});
        }
    }
    return true;
}

TOptional<STextPosition> CDigestSourceMap::FindGeneratedPosition(int32_t SourceIndex, const STextPosition& OriginalPosition) const
{
    const SMapping* Best = nullptr;
    for (const SMapping& Mapping : _Mappings)
    {
        if (Mapping._SourceIndex != SourceIndex || Mapping._Original._Row != OriginalPosition._Row)
        {
            continue;
        }
        if (Mapping._Original._Column == OriginalPosition._Column)
        {
            return Mapping._Generated;
        }
        if (!Best)
        {
            Best = &Mapping;
            continue;
        }
        const bool bBestPrecedes = Best->_Original._Column < OriginalPosition._Column;
        const bool bMappingPrecedes = Mapping._Original._Column < OriginalPosition._Column;
        if (bMappingPrecedes != bBestPrecedes)
        {
            if (bMappingPrecedes)
            {
                Best = &Mapping;
            }
        }
        else if (bMappingPrecedes ? Mapping._Original._Column > Best->_Original._Column : Mapping._Original._Column < Best->_Original._Column)
        {
            Best = &Mapping;
        }
    }
    if (Best)
    {
        return Best->_Generated;
    }
    return {};
}

TOptional<STextPosition> FindFilteredDigestPosition(IFileSystem& FileSystem, const CUTF8StringView& SourceMapPath, const CUTF8StringView& FilteredDigestPath, const CUTF8StringView& UnfilteredDigestPath, const STextPosition& UnfilteredPosition)
{
    const CUTF8String NormalizedSourceMapPath = FilePathUtils::NormalizePath(SourceMapPath);
    CUTF8StringBuilder SourceMapText;
    if (!FileSystem.FileRead(NormalizedSourceMapPath.AsCString(), [&SourceMapText](size_t ByteSize) { return (void*)SourceMapText.AppendBuffer(ByteSize); }))
    {
        return {};
    }
    CDigestSourceMap SourceMap;
    if (!SourceMap.Parse(SourceMapText.ToStringView()))
    {
        ULANG_LOGF(Warning, "The digest source map: %s could not be parsed.", NormalizedSourceMapPath.AsCString());
        return {};
    }

    const CUTF8String SourceMapDirectory = FilePathUtils::GetDirectory(NormalizedSourceMapPath);
    if (SourceMap.GetFile().IsFilled()
        && !ArePathsEqual(ResolveSourceMapPath(SourceMapDirectory, SourceMap.GetFile()), ResolveSourceMapPath(SourceMapDirectory, FilteredDigestPath)))
    {
        return {};
    }

    const CUTF8String ResolvedUnfilteredDigestPath = ResolveSourceMapPath(SourceMapDirectory, UnfilteredDigestPath);
    for (int32_t SourceIndex = 0; SourceIndex < SourceMap.GetSources().Num(); ++SourceIndex)
    {
        if (!ArePathsEqual(ResolveSourceMapPath(SourceMapDirectory, SourceMap.GetSources()[SourceIndex]), ResolvedUnfilteredDigestPath))
        {
            continue;
        }
        if (TOptional<STextPosition> GeneratedPosition = SourceMap.FindGeneratedPosition(SourceIndex, UnfilteredPosition))
        {
            return GeneratedPosition;
        }
    }
    return {};
}
}    // namespace DigestUtils
}    // namespace uLang
