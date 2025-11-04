// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Parser Public API

#pragma once

#include "uLang/Common/Algo/Cases.h"
#include "uLang/Common/Containers/SharedPointerArray.h"
#include "uLang/Common/Misc/Event.h"
#include "uLang/Diagnostics/Glitch.h"

namespace uLang
{
enum class EBuildEvent
{
    PersistentWeakMapDefinition,
    ProductSubclassDefinition,
    FunctionDefinition,
    ClassDefinition,
    TopLevelDefinition,
    UseOfExperimentalDefinition,
    MissingProduct
};

struct SBuildEventInfo
{
    SBuildEventInfo(EBuildEvent Type, uint32_t Int32)
        : Type{Type}
        , Int32{Int32}
    {
    }

    SBuildEventInfo(EBuildEvent Type, CUTF8String String)
        : Type{Type}
        , String{Move(String)}
    {
    }

    SBuildEventInfo() = delete;

    SBuildEventInfo(const SBuildEventInfo&) = delete;

    SBuildEventInfo(SBuildEventInfo&&) = delete;

    SBuildEventInfo& operator=(const SBuildEventInfo&) = delete;

    SBuildEventInfo& operator=(SBuildEventInfo&&) = delete;

    ~SBuildEventInfo()
    {
        if (Type == Cases<EBuildEvent::UseOfExperimentalDefinition, EBuildEvent::MissingProduct>)
        {
            String.~CUTF8String();
        }
        else
        {
            Int32.~uint32_t();
        }
    }

    EBuildEvent Type;
    union
    {
        uint32_t Int32;
        CUTF8String String;
    };
};

/// Various statistics for a given build that can be used in analytics.
struct SBuildStatistics
{
    uint32_t NumPersistentWeakMaps = 0;
    uint32_t NumProductSubclasses = 0;
    uint32_t NumFunctions = 0;
    uint32_t NumClasses = 0;
    uint32_t NumTopLevelDefinitions = 0;
    TArray<CUTF8String> UsesOfExperimentalDefinitions;
    TArray<CUTF8String> MissingProducts;
};

// Accumulated issues for full set of compilation passes
class CDiagnostics : public CSharedMix
{
public:

    // Just warnings (no info or errors)
    ULANG_FORCEINLINE bool                            HasWarnings() const { return _Glitches.ContainsByPredicate([](const SGlitch* Glitch) -> bool { return Glitch->_Result.IsWarning(); }); }
    VERSECOMPILER_API int32_t                         GetWarningNum() const;

    // Just errors (no info or warnings)
    ULANG_FORCEINLINE bool                            HasErrors() const { return _Glitches.ContainsByPredicate([](const SGlitch* Glitch) -> bool { return Glitch->_Result.IsError(); }); }
    VERSECOMPILER_API int32_t                         GetErrorNum() const;

    // Any type of glitch including info, warnings and errors
    ULANG_FORCEINLINE bool                            HasGlitches() const { return _Glitches.IsFilled(); }
    ULANG_FORCEINLINE int32_t                         GetGlitchNum() const { return _Glitches.Num(); }
    ULANG_FORCEINLINE const TSRefArray<SGlitch>&      GetGlitches() const { return _Glitches; }
    ULANG_FORCEINLINE bool                            IsGlitchWithId(uintptr_t VstIdentifier) const { return _Glitches.ContainsByPredicate([VstIdentifier](const SGlitch* Glitch) -> bool { return Glitch->_Locus._VstIdentifier == VstIdentifier; }); }

    ULANG_FORCEINLINE bool HasUseOfExperimentalDefinition() const { return !_Statistics.UsesOfExperimentalDefinitions.IsEmpty(); }
    ULANG_FORCEINLINE const SBuildStatistics& GetStatistics() const
    {
        return _Statistics;
    }

    ULANG_FORCEINLINE void Reset()
    {
        _Glitches.Empty();
    }

    void AppendGlitch(const TSRef<SGlitch>& Glitch)
    {
        _Glitches.Add(Glitch);
        _OnGlitchEvent.Broadcast(Glitch);
    }

    void AppendGlitch(const TSPtr<SGlitch>& Glitch)
    {
        AppendGlitch(Glitch.AsRef());
    }

    ULANG_FORCEINLINE void AppendGlitch(SGlitchResult&& Result, SGlitchLocus&& Locus)
    {
        AppendGlitch(TSRef<SGlitch>::New(Move(Result), Move(Locus)));
    }

    ULANG_FORCEINLINE void AppendGlitch(SGlitchResult&& Result)
    {
        AppendGlitch(TSRef<SGlitch>::New(Move(Result), SGlitchLocus()));
    }

    ULANG_FORCEINLINE void AppendGlitches(TSRefArray<SGlitch>& Glitches)
    {
        for (const TSRef<SGlitch>& NewGlitch : Glitches)
        {
            _OnGlitchEvent.Broadcast(NewGlitch);
        }
        _Glitches.Append(Glitches);
    }

    ULANG_FORCEINLINE void Append(CDiagnostics&& Other)
    {
        for (const TSRef<SGlitch>& NewGlitch : Other._Glitches)
        {
            _OnGlitchEvent.Broadcast(NewGlitch);
        }
        _Glitches.Append(Move(Other._Glitches));

        for (uint32_t I = Other._Statistics.NumPersistentWeakMaps; I != 0; --I)
        {
            _OnBuildStatisticEvent.Broadcast({EBuildEvent::PersistentWeakMapDefinition, 1});
        }
        _Statistics.NumPersistentWeakMaps += Other._Statistics.NumPersistentWeakMaps;

        _OnBuildStatisticEvent.Broadcast({EBuildEvent::ProductSubclassDefinition, Other._Statistics.NumProductSubclasses});
        _Statistics.NumProductSubclasses += Other._Statistics.NumProductSubclasses;

        _Statistics.NumClasses += Other._Statistics.NumClasses;

        _Statistics.NumFunctions += Other._Statistics.NumFunctions;

        _Statistics.NumTopLevelDefinitions += Other._Statistics.NumTopLevelDefinitions;

        for (CUTF8String UseOfExperimentalDefinition : Other._Statistics.UsesOfExperimentalDefinitions)
        {
            _OnBuildStatisticEvent.Broadcast({EBuildEvent::UseOfExperimentalDefinition, Move(UseOfExperimentalDefinition)});
        }
        _Statistics.UsesOfExperimentalDefinitions.Append(Other._Statistics.UsesOfExperimentalDefinitions);

        for (const CUTF8String& MissingProduct : Other._Statistics.MissingProducts)
        {
            _OnBuildStatisticEvent.Broadcast({EBuildEvent::MissingProduct, MissingProduct});
        }
        _Statistics.MissingProducts.Append(Other._Statistics.MissingProducts);
    }

    ULANG_FORCEINLINE void AppendPersistentWeakMap()
    {
        ++_Statistics.NumPersistentWeakMaps;
        _OnBuildStatisticEvent.Broadcast({EBuildEvent::PersistentWeakMapDefinition, 1});
    }

    ULANG_FORCEINLINE void AppendProductSubclasses(uint32_t Count)
    {
        _Statistics.NumProductSubclasses += Count;
        _OnBuildStatisticEvent.Broadcast({EBuildEvent::ProductSubclassDefinition, Count});
    }

    ULANG_FORCEINLINE void AppendFunctionDefinition(const uint32_t Count)
    {
        _Statistics.NumFunctions += Count;
        _OnBuildStatisticEvent.Broadcast({EBuildEvent::FunctionDefinition, 1});
    }

    ULANG_FORCEINLINE void AppendClassDefinition(const uint32_t Count)
    {
        _Statistics.NumClasses += Count;
        _OnBuildStatisticEvent.Broadcast({EBuildEvent::ClassDefinition, 1});
    }

    ULANG_FORCEINLINE void AppendTopLevelDefinition(const uint32_t Count)
    {
        _Statistics.NumTopLevelDefinitions += Count;
        _OnBuildStatisticEvent.Broadcast({EBuildEvent::TopLevelDefinition, 1});
    }

    ULANG_FORCEINLINE void AppendUseOfExperimentalDefinition(CUTF8String UseOfExperimentalDefinition)
    {
        _Statistics.UsesOfExperimentalDefinitions.Emplace(UseOfExperimentalDefinition);
        _OnBuildStatisticEvent.Broadcast({EBuildEvent::UseOfExperimentalDefinition, Move(UseOfExperimentalDefinition)});
    }

    void AppendMissingProduct(CUTF8String MissingProduct)
    {
        _Statistics.MissingProducts.Emplace(MissingProduct);
        _OnBuildStatisticEvent.Broadcast({EBuildEvent::MissingProduct, Move(MissingProduct)});
    }

    using COnGlitchEvent = TEvent<const TSRef<SGlitch>&>;
    COnGlitchEvent::Registrar& OnGlitchEvent() { return _OnGlitchEvent; }

    using COnBuildStatisticEvent = TEvent<const SBuildEventInfo&>;
    COnBuildStatisticEvent::Registrar& OnBuildStatisticEvent() { return _OnBuildStatisticEvent; }

protected:
    // All the issues encountered across all the phases (Parser and SemanticAnalyzer)
    TSRefArray<SGlitch> _Glitches;
 
    SBuildStatistics _Statistics;

    COnGlitchEvent _OnGlitchEvent;
    COnBuildStatisticEvent _OnBuildStatisticEvent;
};
}
