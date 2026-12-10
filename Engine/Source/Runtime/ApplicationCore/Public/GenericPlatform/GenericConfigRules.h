// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/UEOps.h"
#include "Templates/Tuple.h"

DECLARE_LOG_CATEGORY_EXTERN(LogConfigRules, Log, All);

/** An A/B experiment and the group this device is assigned to, from an ABCohort_<Experiment>=<Group> variable */
struct FConfigRulesCohort
{
    FString Experiment;
    FString Group;

    // Orders by Experiment, then Group, ignoring case like FString
    [[nodiscard]] bool UEOpEquals(const FConfigRulesCohort& Other) const { return Tie(Experiment, Group) == Tie(Other.Experiment, Other.Group); }
    [[nodiscard]] bool UEOpLessThan(const FConfigRulesCohort& Other) const { return Tie(Experiment, Group) < Tie(Other.Experiment, Other.Group); }
};

class FGenericConfigRules
{
public:
    /** Parses a rule file based on PredefinedVariables and returns the Variable Map. */
    static APPLICATIONCORE_API TMap<FString, FString> ParseConfigRules(TConstArrayView<uint8> ConfigRulesData, TMap<FString, FString>&& PredefinedVariables);

    /**
     * Returns the A/B cohorts (ABCohort_<Experiment> variables) in ConfigRuleVars, in no particular order. Skips any whose
     * experiment or group is empty or contains ';', '=' or a control character, which would make the formatted list
     * ambiguous or break consumers such as crash reports.
     */
    static APPLICATIONCORE_API TArray<FConfigRulesCohort> GetCohorts(const TMap<FString, FString>& ConfigRuleVars);

    /** Formats the A/B cohorts in ConfigRuleVars as "Experiment=Group;...", sorted by experiment. Empty if there are none. */
    static APPLICATIONCORE_API FString FormatCohorts(const TMap<FString, FString>& ConfigRuleVars);

    /** Like FormatCohorts, but stops before the first cohort that would make it longer than MaxLen characters. bOutTruncated says whether it stopped early. */
    static APPLICATIONCORE_API FString FormatCohorts(const TMap<FString, FString>& ConfigRuleVars, int32 MaxLen, bool& bOutTruncated);
};
