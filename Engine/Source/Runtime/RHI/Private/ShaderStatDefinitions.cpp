// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderStatDefinitions.h"

#if WITH_EDITOR

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "RHI.h"
#include "RHIStrings.h"

namespace UE::ShaderStatDefinitions
{

using FDefinitionArray = TArray<FGenericShaderStatDefinition>;

/** What Get hands out for one platform. Replaced wholesale by a reload rather than mutated, so a caller
 *  already holding the old one is unaffected. */
struct FPlatformEntry
{
	TSharedPtr<const FDefinitionArray> Definitions;
	bool bHasAuthored = false;
};

static FPlatformEntry GShaderStatDefinitions[SP_NumPlatforms];

/** Guards both the entries above and the loaded flag. Only ever held long enough to copy a shared
 *  pointer or to publish a rebuilt set, never across iteration of the definitions themselves. */
static FCriticalSection GShaderStatDefinitionsCS;
static bool GLoadedShaderStatDefinitions = false;

static constexpr const TCHAR* ShaderStatDefinitionSectionPrefix = TEXT("ShaderStatDefinition ");
static const FName InstructionCountStatName(TEXT("Instruction Count"));

/** Gets a string from a section, or empty string if it didn't exist. */
// Prefixed rather than named GetSectionString: DataDrivenShaderPlatformInfo.cpp already has file-scope
// overloads of that name, and FConfigSection being a global type means ADL finds them from here. A unity
// blob holding both files would make every call ambiguous.
static inline FString GetShaderStatSectionString(const FConfigSection& Section, FName Key)
{
	const FConfigValue* Value = Section.Find(Key);
	return Value ? Value->GetValue() : FString();
}

/** Atof returns 0 for anything it cannot parse, so "2,000" or "four" would silently become 0. Warn and
 *  reject instead of quietly honouring the typo. */
static bool ParseFloat(const FString& ValueString, const FString& SectionName, const TCHAR* Key, float& OutValue)
{
	const TCHAR* Cursor = *ValueString;
	const float Parsed = FCString::Atof(Cursor);

	// IsNumeric accepts the empty string and Atof turns it into 0, so `Good=` would author a real
	// threshold of zero. Emptiness has to be rejected before the numeric check, not by it.
	if (ValueString.IsEmpty() || !FMath::IsFinite(Parsed) || !FCString::IsNumeric(Cursor))
	{
		UE_LOGF(LogRHI, Warning, "[%ls] %ls='%ls' is not a number; ignoring it.", *SectionName, Key, *ValueString);
		return false;
	}

	OutValue = Parsed;
	return true;
}

/** A Scale as authored: only the entries its section carried. Overlaying one onto another keeps whatever
 *  it does not mention, which is what lets a narrow section change one value. */
struct FPartialScale
{
	TOptional<float> Good;
	TOptional<float> Bad;
	TOptional<float> Caution;
	TOptional<float> Critical;

	bool IsEmpty() const { return !Good.IsSet() && !Bad.IsSet() && !Caution.IsSet() && !Critical.IsSet(); }
	bool HasEitherEnd() const { return Good.IsSet() || Bad.IsSet(); }

	bool operator==(const FPartialScale& Other) const
	{
		return Good == Other.Good && Bad == Other.Bad && Caution == Other.Caution && Critical == Other.Critical;
	}

	void Overlay(const FPartialScale& Narrower)
	{
		if (Narrower.Good.IsSet())     { Good = Narrower.Good; }
		if (Narrower.Bad.IsSet())      { Bad = Narrower.Bad; }
		if (Narrower.Caution.IsSet())  { Caution = Narrower.Caution; }
		if (Narrower.Critical.IsSet()) { Critical = Narrower.Critical; }
	}
};

/** One section as authored. Everything but StatName is optional, since a section may exist only to adjust
 *  what a broader one already said. */
struct FPartialDefinition
{
	FName StatName;
	TOptional<FText> DisplayName;
	TOptional<FText> Description;
	FPartialScale Scale;
	/** Where the platform wants this stat in the list. Config sections arrive in hash order, so without one
	 *  the order is arbitrary and shifts as stats are added. */
	TOptional<int32> DisplayOrder;
	/** For diagnostics; the label the section carried. */
	FString Label;

	/** Identical in every authored value, not just in identity: a section that differs anywhere still has
	 *  something to contribute and must not be dropped as a duplicate. */
	bool operator==(const FPartialDefinition& Other) const
	{
		const auto SameText = [](const TOptional<FText>& A, const TOptional<FText>& B)
		{
			return A.IsSet() == B.IsSet() && (!A.IsSet() || A->EqualTo(*B));
		};

		return StatName == Other.StatName
			&& Label == Other.Label
			&& DisplayOrder == Other.DisplayOrder
			&& Scale == Other.Scale
			&& SameText(DisplayName, Other.DisplayName)
			&& SameText(Description, Other.Description);
	}

	void Overlay(const FPartialDefinition& Narrower)
	{
		if (Narrower.DisplayName.IsSet()) { DisplayName = Narrower.DisplayName; }
		if (Narrower.Description.IsSet()) { Description = Narrower.Description; }
		if (Narrower.DisplayOrder.IsSet())   { DisplayOrder = Narrower.DisplayOrder; }
		Scale.Overlay(Narrower.Scale);
	}
};

/**
 * Reads `Scale=(Good=100, Caution=50, Critical=35, Bad=25)`, the parenthesised inline-struct form the rest
 * of the engine's config uses. Any subset is accepted: a section that refines a broader one may carry only
 * the entry it changes, as in `Scale=(Bad=800)`. Completeness is checked once, after the overlays.
 */
static void ParsePartialScale(const FString& ScaleString, const FString& SectionName, FPartialScale& OutScale)
{
	FString Inner = ScaleString.TrimStartAndEnd();
	if (!Inner.RemoveFromStart(TEXT("(")) || !Inner.RemoveFromEnd(TEXT(")")))
	{
		UE_LOGF(LogRHI, Warning, "[%ls] Scale='%ls' is not of the form (Good=<number>, Bad=<number>); ignoring it.",
			*SectionName, *ScaleString);
		return;
	}

	TArray<FString> Tokens;
	Inner.ParseIntoArray(Tokens, TEXT(","));
	for (const FString& Token : Tokens)
	{
		FString Key;
		FString Value;
		if (!Token.Split(TEXT("="), &Key, &Value))
		{
			continue;
		}

		Key.TrimStartAndEndInline();
		Value.TrimStartAndEndInline();

		TOptional<float>* Target = nullptr;
		if (Key.Equals(TEXT("Good"), ESearchCase::IgnoreCase))          { Target = &OutScale.Good; }
		else if (Key.Equals(TEXT("Bad"), ESearchCase::IgnoreCase))      { Target = &OutScale.Bad; }
		else if (Key.Equals(TEXT("Caution"), ESearchCase::IgnoreCase))  { Target = &OutScale.Caution; }
		else if (Key.Equals(TEXT("Critical"), ESearchCase::IgnoreCase)) { Target = &OutScale.Critical; }
		else
		{
			UE_LOGF(LogRHI, Warning, "[%ls] Scale has an unknown entry '%ls'; only Good, Bad, Caution and Critical are read.",
				*SectionName, *Key);
			continue;
		}

		float Parsed = 0.f;
		if (ParseFloat(Value, SectionName, *FString::Printf(TEXT("Scale %s"), *Key), Parsed))
		{
			*Target = Parsed;
		}
	}
}

/**
 * Turns a fully overlaid scale into a usable one, or nothing. Validation lives here rather than in the
 * parse because an entry may have arrived from a broader section: only the merged result is meaningful.
 */
static TOptional<FShaderStatScale> MaterialiseScale(const FPartialScale& Partial, FName StatName, const FString& Context)
{
	if (Partial.IsEmpty())
	{
		return {};
	}

	// Dropped whole rather than half-applied: one end alone would leave the other at a value nobody chose,
	// and since the two are compared to find the direction, that silently inverts everything below.
	if (!Partial.Good.IsSet() || !Partial.Bad.IsSet())
	{
		UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions '%ls' on %ls ends up with only one of Scale Good/Bad, counting anything it inherits; ignoring the scale.",
			*StatName.ToString(), *Context);
		return {};
	}

	// Nothing can sit between two identical ends, so every value would map to maximally bad.
	if (Partial.Good.GetValue() == Partial.Bad.GetValue())
	{
		UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions '%ls' on %ls has Scale Good and Bad both %g, which is not a range; ignoring it.",
			*StatName.ToString(), *Context, Partial.Good.GetValue());
		return {};
	}

	FShaderStatScale Scale;
	Scale.Good = Partial.Good.GetValue();
	Scale.Bad = Partial.Bad.GetValue();

	// A threshold outside the ends can never be reached from the good side, and Critical on the good side
	// of Caution would report Critical first. Both are authoring slips a reader of one line can see, so
	// they are called out rather than honoured.
	const bool bHigherIsWorse = Scale.Bad > Scale.Good;
	auto IsWithinScale = [&Scale, bHigherIsWorse](float Value)
	{
		return bHigherIsWorse ? (Value >= Scale.Good && Value <= Scale.Bad) : (Value <= Scale.Good && Value >= Scale.Bad);
	};

	auto AcceptThreshold = [&](const TCHAR* Key, const TOptional<float>& Value, TOptional<float>& OutAccepted)
	{
		if (!Value.IsSet())
		{
			return;
		}
		if (!IsWithinScale(Value.GetValue()))
		{
			UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions '%ls' on %ls has Scale %ls=%g outside Good=%g..Bad=%g, so it can never be reached; ignoring it.",
				*StatName.ToString(), *Context, Key, Value.GetValue(), Scale.Good, Scale.Bad);
			return;
		}
		OutAccepted = Value;
	};

	AcceptThreshold(TEXT("Caution"), Partial.Caution, Scale.Caution);
	AcceptThreshold(TEXT("Critical"), Partial.Critical, Scale.Critical);

	if (Scale.Caution.IsSet() && Scale.Critical.IsSet())
	{
		const bool bCriticalIsWorse = bHigherIsWorse
			? Scale.Critical.GetValue() > Scale.Caution.GetValue()
			: Scale.Critical.GetValue() < Scale.Caution.GetValue();
		if (!bCriticalIsWorse)
		{
			UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions '%ls' on %ls has Scale Critical=%g no worse than Caution=%g; ignoring Critical.",
				*StatName.ToString(), *Context, Scale.Critical.GetValue(), Scale.Caution.GetValue());
			Scale.Critical.Reset();
		}
	}

	return Scale;
}

/** One parsed section, before it is matched up with anything else. */
struct FGatheredSection
{
	FPartialDefinition Definition;
	/** Every shader platform the section's ShaderPlatforms key named. Its size is the section's breadth. */
	TArray<EShaderPlatform> ShaderPlatforms;
};

/**
 * Reads one [ShaderStatDefinition <Label>] section. The label is opaque: it exists so that a project layer
 * reusing it merges key by key over the engine's, and plays no part in matching definitions up. What a
 * section applies to is ShaderPlatforms, and which stat it speaks about is StatName.
 */
static bool GatherSection(const FString& SectionName, const FConfigSection& SectionSettings, FGatheredSection& OutGathered)
{
	const FString ShaderPlatformList = GetShaderStatSectionString(SectionSettings, FName("ShaderPlatforms"));
	if (ShaderPlatformList.IsEmpty())
	{
		UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions section [%ls] must specify ShaderPlatforms.", *SectionName);
		return false;
	}

	TArray<FString> PlatformNames;
	ShaderPlatformList.ParseIntoArray(PlatformNames, TEXT(","));
	for (FString& PlatformName : PlatformNames)
	{
		// Trimmed so a space after a comma is a formatting choice rather than a parse failure.
		PlatformName.TrimStartAndEndInline();
		if (PlatformName.IsEmpty())
		{
			continue;
		}

		const EShaderPlatform ShaderPlatform = ParseShaderPlatform(*PlatformName);
		if (ShaderPlatform == SP_NumPlatforms)
		{
			UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions section [%ls] names an unknown ShaderPlatform '%ls'.", *SectionName, *PlatformName);
			continue;
		}

		OutGathered.ShaderPlatforms.AddUnique(ShaderPlatform);
	}

	if (OutGathered.ShaderPlatforms.IsEmpty())
	{
		return false;
	}

	FPartialDefinition& Definition = OutGathered.Definition;
	Definition.Label = SectionName;

	// The one required field beyond ShaderPlatforms: it is what ties a narrow section to the broader one it
	// refines, so a typo here declares a separate stat rather than overriding anything.
	Definition.StatName = *GetShaderStatSectionString(SectionSettings, FName("StatName"));
	if (Definition.StatName.IsNone())
	{
		UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions section [%ls] must specify a StatName.", *SectionName);
		return false;
	}

	const FString DisplayNameString = GetShaderStatSectionString(SectionSettings, FName("DisplayName"));
	if (!DisplayNameString.IsEmpty())
	{
		FText DisplayName;
		FTextStringHelper::ReadFromBuffer(*DisplayNameString, DisplayName);
		Definition.DisplayName = DisplayName;
	}

	const FString DescriptionString = GetShaderStatSectionString(SectionSettings, FName("Description"));
	if (!DescriptionString.IsEmpty())
	{
		FText Description;
		FTextStringHelper::ReadFromBuffer(*DescriptionString, Description);
		Definition.Description = Description;
	}

	const FString ScaleString = GetShaderStatSectionString(SectionSettings, FName("Scale"));
	if (!ScaleString.IsEmpty())
	{
		ParsePartialScale(ScaleString, SectionName, Definition.Scale);
	}

	const FString DisplayOrderString = GetShaderStatSectionString(SectionSettings, FName("DisplayOrder"));
	if (!DisplayOrderString.IsEmpty())
	{
		if (DisplayOrderString.IsNumeric())
		{
			Definition.DisplayOrder = FCString::Atoi(*DisplayOrderString);
		}
		else
		{
			UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions section [%ls] DisplayOrder='%ls' is not a whole number; ignoring it.",
				*SectionName, *DisplayOrderString);
		}
	}

	return true;
}

/**
 * Every known platform is loaded, not just the running one, since the editor reports target stats from the
 * host. The {ENGINE}/Config/{PLATFORM}/ redirect keeps each platform's file in its own folder.
 *
 * Two passes, because config sections arrive in TMap order and a section that refines another may be seen
 * first. Everything is gathered, then resolved per (shader platform, StatName) by applying the broadest
 * section first and the narrowest last, so the result does not depend on iteration order.
 */
static void LoadShaderStatDefinitions(FDefinitionArray(&OutDefinitions)[SP_NumPlatforms], bool(&OutHasAuthored)[SP_NumPlatforms], bool bForceReload)
{
	TArray<FGatheredSection> Gathered;

	// Labels already seen, to catch the case a project Default layer can leak through: the same label in
	// two platforms' files, where a key one of them leaves unset takes effect in the other.
	TMap<FString, TArray<EShaderPlatform>> LabelPlatforms;

	// A section applies to the shader platforms it lists, but it is read from one platform's config
	// hierarchy. Anything outside that platform is dropped here so one platform's file cannot author
	// another's definitions. A project's Default layer carries no {PLATFORM} token and is therefore read
	// once per platform, so its sections survive on whichever iteration owns each shader platform.
	TSet<EShaderPlatform> KeptAnywhere;
	TMap<EShaderPlatform, FString> DroppedBy;

	for (const TPair<FName, FDataDrivenPlatformInfo>& PlatformPair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
	{
		const FString PlatformName = PlatformPair.Key.ToString();

		FConfigFile ConfigFile;
		if (!FConfigCacheIni::LoadLocalIniFile(ConfigFile, TEXT("ShaderStatDefinitions"), /*bIsBaseIniName*/ true, *PlatformName, bForceReload))
		{
			continue;
		}

		for (const TPair<FString, FConfigSection>& Section : AsConst(ConfigFile))
		{
			if (!Section.Key.StartsWith(ShaderStatDefinitionSectionPrefix))
			{
				continue;
			}

			FGatheredSection Candidate;
			if (!GatherSection(Section.Key, Section.Value, Candidate))
			{
				continue;
			}

			const FName ConfigPlatform = PlatformPair.Key;
			for (int32 Index = Candidate.ShaderPlatforms.Num() - 1; Index >= 0; --Index)
			{
				const EShaderPlatform ShaderPlatform = Candidate.ShaderPlatforms[Index];
				if (FDataDrivenShaderPlatformInfo::GetPlatformName(ShaderPlatform) == ConfigPlatform)
				{
					KeptAnywhere.Add(ShaderPlatform);
				}
				else
				{
					DroppedBy.FindOrAdd(ShaderPlatform, Candidate.Definition.Label);
					Candidate.ShaderPlatforms.RemoveAt(Index);
				}
			}

			if (Candidate.ShaderPlatforms.IsEmpty())
			{
				continue;
			}

			// A project's {PROJECT}/Config/Default*.ini carries no {PLATFORM} token, so it merges into every
			// iteration of the loop above and arrives here once per registered platform. Identical arrivals
			// are dropped rather than overlaid repeatedly; overlaying is idempotent, but this keeps the
			// breadth ordering below free of duplicates.
			const bool bAlreadyGathered = Gathered.ContainsByPredicate([&Candidate](const FGatheredSection& Existing)
			{
				return Existing.ShaderPlatforms == Candidate.ShaderPlatforms
					&& Existing.Definition == Candidate.Definition;
			});
			if (bAlreadyGathered)
			{
				continue;
			}

			if (const TArray<EShaderPlatform>* SeenPlatforms = LabelPlatforms.Find(Candidate.Definition.Label))
			{
				// Only differing sets are a problem. The same label covering the same platforms is how a
				// project layer overrides a key, which is the point of the label.
				if (*SeenPlatforms != Candidate.ShaderPlatforms)
				{
					UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions label [%ls] is used for two different sets of ShaderPlatforms. A shared label lets a key one file leaves unset take effect in the other, so give each platform its own label.",
						*Candidate.Definition.Label);
				}
			}
			else
			{
				LabelPlatforms.Add(Candidate.Definition.Label, Candidate.ShaderPlatforms);
			}

			Gathered.Add(MoveTemp(Candidate));
		}
	}

	// Only a shader platform that no config folder ever claimed is a real mistake. One dropped here but
	// kept elsewhere is just a project Default layer being read once per platform.
	for (const TPair<EShaderPlatform, FString>& Dropped : DroppedBy)
	{
		if (!KeptAnywhere.Contains(Dropped.Key))
		{
			UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions section [%ls] lists %ls, which belongs to another platform's config. Declare it in that platform's own ShaderStatDefinitions.ini.",
				*Dropped.Value, *LexToString(Dropped.Key));
		}
	}

	// Broadest first. Equal breadth has no natural winner, so the label decides and says so, which at least
	// makes the outcome the same on every machine.
	Gathered.Sort([](const FGatheredSection& A, const FGatheredSection& B)
	{
		if (A.ShaderPlatforms.Num() != B.ShaderPlatforms.Num())
		{
			return A.ShaderPlatforms.Num() > B.ShaderPlatforms.Num();
		}
		return A.Definition.Label < B.Definition.Label;
	});

	// (shader platform, StatName) to what the sections so far have said about it.
	TMap<TTuple<EShaderPlatform, FName>, FPartialDefinition> Resolved;

	// How broad the section that last spoke for a (shader platform, stat) was, so two of equal breadth can be
	// called out: nothing about the data says which of them should win.
	TMap<TTuple<EShaderPlatform, FName>, int32> ResolvedBreadth;

	for (const FGatheredSection& Gather : Gathered)
	{
		for (EShaderPlatform ShaderPlatform : Gather.ShaderPlatforms)
		{
			const TTuple<EShaderPlatform, FName> Key(ShaderPlatform, Gather.Definition.StatName);
			if (FPartialDefinition* Existing = Resolved.Find(Key))
			{
				if (ResolvedBreadth.FindRef(Key) == Gather.ShaderPlatforms.Num())
				{
					UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions [%ls] and [%ls] both list %d shader platform(s) and both describe '%ls' on %ls, so which one wins is decided by label order rather than by anything meaningful. Make one of them narrower.",
						*Existing->Label, *Gather.Definition.Label, Gather.ShaderPlatforms.Num(),
						*Gather.Definition.StatName.ToString(), *LexToString(ShaderPlatform));
				}
				Existing->Overlay(Gather.Definition);
				ResolvedBreadth.Add(Key, Gather.ShaderPlatforms.Num());
			}
			else
			{
				// Nothing broader to build on. A section that sets neither end of the scale was almost
				// certainly meant to refine something, so name the likely cause rather than leaving
				// MaterialiseScale to complain about a half-built range.
				if (!Gather.Definition.Scale.IsEmpty() && !Gather.Definition.Scale.HasEitherEnd())
				{
					UE_LOGF(LogRHI, Warning, "ShaderStatDefinitions [%ls] looks like it refines another section, but nothing declares StatName='%ls' for %ls. Check StatName matches the section it is meant to adjust.",
						*Gather.Definition.Label, *Gather.Definition.StatName.ToString(), *LexToString(ShaderPlatform));
				}
				Resolved.Add(Key, Gather.Definition);
				ResolvedBreadth.Add(Key, Gather.ShaderPlatforms.Num());
			}
		}
	}

	// DisplayOrder for each (shader platform, stat) that carried one, so the arrays can be put in the order the
	// platform asked for once they are complete. DisplayOrder is an authoring concern, so it does not belong on
	// FGenericShaderStatDefinition itself.
	TMap<TTuple<EShaderPlatform, FName>, int32> DisplayOrders;

	for (const TPair<TTuple<EShaderPlatform, FName>, FPartialDefinition>& Pair : Resolved)
	{
		const EShaderPlatform ShaderPlatform = Pair.Key.Get<0>();
		const FPartialDefinition& Partial = Pair.Value;

		FGenericShaderStatDefinition Definition;
		Definition.StatName = Partial.StatName;
		Definition.DisplayName = Partial.DisplayName.Get(FText::FromName(Partial.StatName));
		Definition.Description = Partial.Description.Get(FText::GetEmpty());
		Definition.Scale = MaterialiseScale(Partial.Scale, Partial.StatName, LexToString(ShaderPlatform));

		DisplayOrders.Add(Pair.Key, Partial.DisplayOrder.Get(MAX_int32));

		OutDefinitions[ShaderPlatform].Add(MoveTemp(Definition));
		OutHasAuthored[ShaderPlatform] = true;
	}

	// Config sections arrive in hash order, so without this the rows would sit in an arbitrary order that
	// moves whenever a stat is added. Anything with no DisplayOrder goes last, and StatName breaks ties so the
	// result is the same on every machine either way.
	for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
	{
		const EShaderPlatform ShaderPlatform = (EShaderPlatform)PlatformIndex;
		OutDefinitions[PlatformIndex].Sort([&DisplayOrders, ShaderPlatform](const FGenericShaderStatDefinition& A, const FGenericShaderStatDefinition& B)
		{
			const int32 OrderA = DisplayOrders.FindRef(TTuple<EShaderPlatform, FName>(ShaderPlatform, A.StatName), MAX_int32);
			const int32 OrderB = DisplayOrders.FindRef(TTuple<EShaderPlatform, FName>(ShaderPlatform, B.StatName), MAX_int32);
			if (OrderA != OrderB)
			{
				return OrderA < OrderB;
			}
			return A.StatName.LexicalLess(B.StatName);
		});
	}
}

/** The complexity budget from the target platform's own Engine.ini rather than the host's, so a platform
 *  that overrides it is graded against its own number. Read through config because RHI cannot depend on
 *  Engine, which also means a runtime `shadercomplexity max` override is not picked up. */
static float GetTargetComplexityBudget(EShaderPlatform ShaderPlatform, bool bForceReload)
{
	const bool bMobile = FDataDrivenShaderPlatformInfo::GetMaxFeatureLevel(ShaderPlatform) < ERHIFeatureLevel::SM5;
	const TCHAR* Key = bMobile ? TEXT("MaxES3PixelShaderAdditiveComplexityCount") : TEXT("MaxPixelShaderAdditiveComplexityCount");

	float Budget = bMobile ? 800.f : 2000.f;

	// GetPlatformName, not GetName: the config hierarchy's {PLATFORM} token is the platform ("Windows"),
	// where GetName is the shader platform ("PCD3D_SM6"), which names no config folder.
	const FName PlatformName = FDataDrivenShaderPlatformInfo::GetPlatformName(ShaderPlatform);
	FConfigFile ConfigFile;
	if (FConfigCacheIni::LoadLocalIniFile(ConfigFile, TEXT("Engine"), /*bIsBaseIniName*/ true, *PlatformName.ToString(), bForceReload))
	{
		ConfigFile.GetFloat(TEXT("/Script/Engine.Engine"), Key, Budget);
	}

	return Budget;
}

/** Gives Instruction Count a scale from the platform's Engine.ini budget when it has none of its own.
 *  An authored Scale wins; authored metadata without one still gets graded. */
static void EnsureInstructionCountDefinitions(FDefinitionArray(&OutDefinitions)[SP_NumPlatforms], bool bForceReload)
{
	for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
	{
		const EShaderPlatform ShaderPlatform = (EShaderPlatform)PlatformIndex;
		if (!FDataDrivenShaderPlatformInfo::IsValid(ShaderPlatform))
		{
			continue;
		}

		FDefinitionArray& Definitions = OutDefinitions[ShaderPlatform];
		FGenericShaderStatDefinition* Existing = Definitions.FindByPredicate(
			[](const FGenericShaderStatDefinition& Candidate) { return Candidate.StatName == InstructionCountStatName; });

		// A platform that authored its own scale has said what it wants. One that authored only a name or a
		// description has not, so it still gets the budget rather than going ungraded.
		if (Existing && Existing->Scale.IsSet())
		{
			continue;
		}

		FShaderStatScale Scale;
		Scale.Good = 0.f;
		Scale.Bad = GetTargetComplexityBudget(ShaderPlatform, bForceReload);

		if (Existing)
		{
			Existing->Scale = Scale;
			continue;
		}

		// Inserted rather than appended: this runs after the DisplayOrder sort, so appending would put the
		// headline number below every stat the platform did declare. Leading is the sensible default when the
		// platform has expressed no opinion about where it goes.
		Definitions.Insert(FGenericShaderStatDefinition(), 0);
		FGenericShaderStatDefinition& Definition = Definitions[0];
		Definition.StatName = InstructionCountStatName;
		Definition.DisplayName = NSLOCTEXT("ShaderStatDefinitions", "InstructionCountDisplayName", "Instruction Count");
		Definition.Description = NSLOCTEXT("ShaderStatDefinitions", "InstructionCountDescription",
			"Instructions in the compiled shader. Graded against this platform's configured MaxPixelShaderAdditiveComplexityCount, since it declares no range of its own.");
		Definition.Scale = Scale;
	}
}

/** Builds a complete new set and publishes it. Nothing already handed out is touched, so a reader
 *  iterating an older set is unaffected. Callers hold GShaderStatDefinitionsCS. */
static void RebuildDefinitions(bool bForceReload)
{
	FDefinitionArray Built[SP_NumPlatforms];
	bool bHasAuthored[SP_NumPlatforms] = {};

	LoadShaderStatDefinitions(Built, bHasAuthored, bForceReload);
	EnsureInstructionCountDefinitions(Built, bForceReload);

	for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
	{
		FPlatformEntry& Entry = GShaderStatDefinitions[PlatformIndex];
		Entry.Definitions = MakeShared<const FDefinitionArray>(MoveTemp(Built[PlatformIndex]));
		Entry.bHasAuthored = bHasAuthored[PlatformIndex];
	}
}

FDefinitions Get(EShaderPlatform Platform)
{
	check(FDataDrivenShaderPlatformInfo::IsValid(Platform));

	FScopeLock ScopeLock(&GShaderStatDefinitionsCS);

	// Lazy rather than from FDataDrivenShaderPlatformInfo::Initialize(): resolving the config hierarchy per
	// platform costs hundreds of filesystem probes on a boot path almost nothing reads this from.
	if (!GLoadedShaderStatDefinitions)
	{
		RebuildDefinitions(/*bForceReload*/ false);
		GLoadedShaderStatDefinitions = true;
	}

	const FPlatformEntry& Entry = GShaderStatDefinitions[Platform];
	return FDefinitions(Entry.Definitions.ToSharedRef(), Entry.bHasAuthored);
}

FSimpleMulticastDelegate& OnReloaded()
{
	static FSimpleMulticastDelegate Delegate;
	return Delegate;
}

void Reload()
{
	{
		FScopeLock ScopeLock(&GShaderStatDefinitionsCS);

		// Forced, because the config system caches the layered ini it assembled the first time; without this
		// the reload would re-parse that copy and nothing authored on disk would apply.
		RebuildDefinitions(/*bForceReload*/ true);
		GLoadedShaderStatDefinitions = true;
	}

	// Outside the lock: subscribers re-extract statistics and touch Slate, and holding this across that
	// invites a deadlock against anything reading definitions on the way.
	OnReloaded().Broadcast();
}

float ComputeBadness(EShaderPlatform Platform, FName StatName, float RawValue)
{
	for (const FGenericShaderStatDefinition& Definition : Get(Platform))
	{
		if (Definition.StatName != StatName)
		{
			continue;
		}

		if (!Definition.Scale.IsSet())
		{
			break;
		}

		// GetMappedRangeValueClamped handles both directions, so Good > Bad needs no extra flag. The parser
		// rejects an empty range, so this cannot divide by zero.
		const FShaderStatScale& Scale = Definition.Scale.GetValue();
		return FMath::GetMappedRangeValueClamped(FVector2f(Scale.Good, Scale.Bad), FVector2f(0.f, 1.f), RawValue);
	}

	return -1.f;
}

EShaderStatConcern GetConcern(const FGenericShaderStatDefinition& Definition, float RawValue)
{
	// Thresholds live inside the scale, so there is nothing to compare against without one.
	if (!Definition.Scale.IsSet())
	{
		return EShaderStatConcern::None;
	}

	// The same Good-to-Bad ordering that sets the gradient's direction decides which way a threshold is
	// crossed, so one authored number reads correctly whether the stat is too high or too low.
	const FShaderStatScale& Scale = Definition.Scale.GetValue();
	const bool bHigherIsWorse = Scale.Bad > Scale.Good;
	auto HasReached = [bHigherIsWorse, RawValue](const TOptional<float>& Threshold)
	{
		return Threshold.IsSet() && (bHigherIsWorse ? RawValue >= Threshold.GetValue() : RawValue <= Threshold.GetValue());
	};

	if (HasReached(Scale.Critical))
	{
		return EShaderStatConcern::Critical;
	}
	if (HasReached(Scale.Caution))
	{
		return EShaderStatConcern::Caution;
	}
	return EShaderStatConcern::None;
}

EShaderStatConcern GetConcern(EShaderPlatform Platform, FName StatName, float RawValue)
{
	for (const FGenericShaderStatDefinition& Definition : Get(Platform))
	{
		if (Definition.StatName == StatName)
		{
			return GetConcern(Definition, RawValue);
		}
	}

	return EShaderStatConcern::None;
}

} // namespace UE::ShaderStatDefinitions

static FAutoConsoleCommand GReloadShaderStatDefinitionsCmd(
	TEXT("r.ShaderStatDefinitions.Reload"),
	TEXT("Re-read the [ShaderStatDefinition ...] sections from the ShaderStatDefinitions config files, and refresh anything showing them."),
	FConsoleCommandDelegate::CreateStatic(&UE::ShaderStatDefinitions::Reload));

#endif // WITH_EDITOR
