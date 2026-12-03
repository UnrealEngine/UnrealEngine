// Copyright Epic Games, Inc. All Rights Reserved.

// Included by LegacyVerseTestScriptCmd.cpp while VERSE_TEST_SCRIPT_RUNTIME is 0: what stands in for the engine.

#include "Compiler/Legacy/CompilerPasses/IPostIrFilter.h"
#include "Compiler/Legacy/HostServices/FileSystem.h"
#include "Compiler/Legacy/Parser/ParserPass.h"
#include "Compiler/Legacy/SemanticAnalyzer/IRGeneratorPass.h"
#include "Compiler/Legacy/SourceProject/SourceFileProject.h"

#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "UObject/NameTypes.h"

// Stand-ins for the engine names the code below uses.
struct FULangConversionUtils
{
    static FString ULangStrToFString(const uLang::CUTF8StringView& String)
    {
        return FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(String._Begin), String.ByteLen()));
    }
    static uLang::CUTF8String FStringToULangStr(const FString& String)
    {
        const FTCHARToUTF8 Utf8(*String, String.Len());
        return uLang::CUTF8String(uLang::CUTF8StringView(Utf8.Get(), size_t(Utf8.Length())));
    }
    static FName ULangStrToFName(const uLang::CUTF8StringView& String) { return FName(*ULangStrToFString(String)); }
};

enum class EVersePackageType : uint8
{
    VNI,
    Content,
    PublishedContent,
    Assets
};

inline TOptional<EVersePackageType> ToVersePackageType(const FStringView String)
{
    if (String == TEXT("VNI"))
    {
        return {EVersePackageType::VNI};
    }
    if (String == TEXT("Content"))
    {
        return {EVersePackageType::Content};
    }
    if (String == TEXT("PublishedContent"))
    {
        return {EVersePackageType::PublishedContent};
    }
    if (String == TEXT("Assets"))
    {
        return {EVersePackageType::Assets};
    }
    return {};
}

struct ISolIdeDataSource
{
    static constexpr const char* DefaultDataSourceName = "SolIdeDataSources";
};

namespace VerseLegacy {
using uLang::ELogVerbosity;
}

namespace VerseLegacy::Verse {
// A runtime diagnostic is known by name only.
using ERuntimeDiagnostic = uLang::CUTF8String;

namespace Names {
template <typename CharType> const CharType* GetAssetsSubPathForPackageName()
{
    return reinterpret_cast<const CharType*>("Assets");
}
} // namespace Names
} // namespace VerseLegacy::Verse

namespace VerseLegacy {
namespace {
// The limiters are named, not applied.
struct SAssertOption
{
    const char* Name;
};

constexpr SAssertOption GAssertOptions[] = {
    {"AllComputationLimits"},
    {"LoopIterationLimit"},
    {"RecursionLimit"},
    {"HangTimeLimit"},
    {"UObjectLimit"},
};

// Any name that is not a limiter is taken as a runtime diagnostic's, unchecked.
::TOptional<Verse::ERuntimeDiagnostic> FindRuntimeDiagnosticByName(const CUTF8String& Name)
{
    for (const SAssertOption& KnownOption : GAssertOptions)
    {
        if (Name == CUTF8StringView(KnownOption.Name))
        {
            return {};
        }
    }
    return Name;
}

} // namespace
} // namespace VerseLegacy
