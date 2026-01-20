// Copyright Epic Games, Inc. All Rights Reserved.

#include "MemoryExportCommandParser.h"

namespace UE::Insights::MemoryProfiler
{
DEFINE_LOG_CATEGORY(LogMemoryCommandParser);

FMemoryExportCommandParser::FMemoryExportCommandParser() :
	TimeA(-1.0), TimeB(-1.0), TimeC(-1.0), TimeD(-1.0), MaxResults(0)
{

}

bool FMemoryExportCommandParser::ParseParameters(const TCHAR* Cmd, FOutputDevice& Ar)
{
	UE_LOG(LogMemoryCommandParser, Log, TEXT("Validating parameters necessary to execute chosen rule..."));
	const bool UseEscape = true;
	while (Cmd && Cmd[0] != TEXT('\0'))
	{
		FString Token;
		if (FParse::Token(Cmd, Token, UseEscape))
		{
			UE_LOG(LogMemoryCommandParser, Log, TEXT("Reading Parameter %s"), *Token);

			static constexpr TCHAR RuleToken[] = TEXT("-Rule=");
			static constexpr TCHAR OutputToken[] = TEXT("-Output=");
			static constexpr TCHAR BookmarkAToken[] = TEXT("-BookmarkA=");
			static constexpr TCHAR BookmarkBToken[] = TEXT("-BookmarkB=");
			static constexpr TCHAR BookmarkCToken[] = TEXT("-BookmarkC=");
			static constexpr TCHAR BookmarkDToken[] = TEXT("-BookmarkD=");
			static constexpr TCHAR TimeAToken[] = TEXT("-TimeA=");
			static constexpr TCHAR TimeBToken[] = TEXT("-TimeB=");
			static constexpr TCHAR TimeCToken[] = TEXT("-TimeC=");
			static constexpr TCHAR TimeDToken[] = TEXT("-TimeD=");
			static constexpr TCHAR MaxResultsToken[] = TEXT("-MaxResults=");
			static constexpr TCHAR ColumnsToken[] = TEXT("-Columns=");

			if (Token.StartsWith(RuleToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(RuleToken) - 1);
				Token.TrimQuotesInline();
				if (Token.IsEmpty())
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Exporter stopped because no Rule was provided. Please, specify one. Ex: -Rule=AaBCf"));
					return false;
				}
				const QueryRule* RuleEnumPtr = QueryRuleMap().Find(Token);
				if (RuleEnumPtr == nullptr)
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Exporter stopped because Rule (%s) is not a valid one"), *Token);
					TArray<FString> RuleNames;
					QueryRuleMap().GetKeys(RuleNames);
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Try one of the following Rules only: [%s]"), *FString::Join(RuleNames, TEXT(" | ")));
					return false;
				}
				Rule = Token;
				RuleEnum = *RuleEnumPtr;
			}
			else if (Token.StartsWith(OutputToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(OutputToken) - 1);
				Token.TrimQuotesInline();
				OutputPath = Token;
			}
			else if (Token.StartsWith(BookmarkAToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(BookmarkAToken) - 1);
				Token.TrimQuotesInline();
				BookmarkA = Token;
			}
			else if (Token.StartsWith(BookmarkBToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(BookmarkBToken) - 1);
				Token.TrimQuotesInline();
				BookmarkB = Token;
			}
			else if (Token.StartsWith(BookmarkCToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(BookmarkCToken) - 1);
				Token.TrimQuotesInline();
				BookmarkC = Token;
			}
			else if (Token.StartsWith(BookmarkDToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(BookmarkDToken) - 1);
				Token.TrimQuotesInline();
				BookmarkD = Token;
			}
			else if (Token.StartsWith(TimeAToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(TimeAToken) - 1);
				if (Token.IsEmpty())
				{
					continue;
				}
				if (!Token.IsNumeric())
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("TimeA value %s is not a valid number"), *Token);
					return false;
				}
				TimeA = FCString::Atod(*Token);
				if (TimeA < 0.0)
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Cannot pass a negative value (%.2f) for TimeA"), TimeA);
					return false;
				}
			}
			else if (Token.StartsWith(TimeBToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(TimeBToken) - 1);
				if (Token.IsEmpty())
				{
					continue;
				}
				if (!Token.IsNumeric())
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("TimeB value %s is not a valid number"), *Token);
					return false;
				}
				TimeB = FCString::Atod(*Token);
				if (TimeB < 0.0)
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Cannot pass a negative value (%.2f) for TimeB"), TimeB);
					return false;
				}
			}
			else if (Token.StartsWith(TimeCToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(TimeCToken) - 1);
				if (Token.IsEmpty())
				{
					continue;
				}
				if (!Token.IsNumeric())
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("TimeC value %s is not a valid number"), *Token);
					return false;
				}
				TimeC = FCString::Atod(*Token);
				if (TimeC < 0.0)
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Cannot pass a negative value (%.2f) for TimeC"), TimeC);
					return false;
				}
			}
			else if (Token.StartsWith(TimeDToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(TimeDToken) - 1);
				if (Token.IsEmpty())
				{
					continue;
				}
				if (!Token.IsNumeric())
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("TimeD value %s is not a valid number"), *Token);
					return false;
				}
				TimeD = FCString::Atod(*Token);
				if (TimeD < 0.0)
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Cannot pass a negative value (%.2f) for TimeD"), TimeD);
					return false;
				}
			}
			else if (Token.StartsWith(MaxResultsToken))
			{
				// If user pass the parameter without values or with garbage, Atoi handles it
				// and MaxResults will default to 0
				Token.RightChopInline(UE_ARRAY_COUNT(MaxResultsToken) - 1);
				MaxResults = FCString::Atoi(*Token);
				if (MaxResults < 0)
				{
					UE_LOG(LogMemoryCommandParser, Error, TEXT("Cannot pass a negative value (%d) for MaxResults"), MaxResults);
					return false;
				}
			}
			else if (Token.StartsWith(ColumnsToken))
			{
				Token.RightChopInline(UE_ARRAY_COUNT(ColumnsToken) - 1);
				Columns = Token;
			}
			else
			{
				UE_LOG(LogMemoryCommandParser, Warning, TEXT("Skipped unknown parameter: %s"), *Token);
			}
		}
		else
		{
			UE_LOG(LogMemoryCommandParser, Error, TEXT("Failed parsing command parameters at: %s"), Cmd);
			return false;
		}
	}
	return true;
}

bool FMemoryExportCommandParser::ValidateParameters(const FMemoryExporter& Exporter)
{
	// Validate required parameters
	if (Rule.IsEmpty())
	{
		UE_LOG(LogMemoryCommandParser, Error, TEXT("Rule must be specified. Ex: -Rule=AaBCf"));
		return false;
	}

	// TODO: Implement all exporter rules. 
	// Only AaBCf is implemented
	if (RuleEnum != QueryRule::AaBCf)
	{
		UE_LOG(LogMemoryCommandParser, Error, TEXT("Rule '%s' not implemented yet via command line. Please use the UI."), *Rule);
		return false;
	}

	// All rules need OutputPath
	if (OutputPath.IsEmpty())
	{
		UE_LOG(LogMemoryCommandParser, Error, TEXT("Missing required parameter: -Output=\"path/to/file.csv\""));
		return false;
	}

	// Validate Time usages based off of rule groups
	if (!ValidTimeParameters(RuleEnum, RulesUsingTimeA(), BookmarkA, TimeA, TEXT("A"), Exporter))
	{
		return false;
	}
	if (!ValidTimeParameters(RuleEnum, RulesUsingTimeB(), BookmarkB, TimeB, TEXT("B"), Exporter))
	{
		return false;
	}
	if (!ValidTimeParameters(RuleEnum, RulesUsingTimeC(), BookmarkC, TimeC, TEXT("C"), Exporter))
	{
		return false;
	}
	if (!ValidTimeParameters(RuleEnum, RulesUsingTimeD(), BookmarkD, TimeD, TEXT("D"), Exporter))
	{
		return false;
	}
	return true;
}

bool FMemoryExportCommandParser::ValidTimeParameters(QueryRule RuleEnumerator, 
	const TSet<QueryRule>& RulesUsingTimeX, 
	const FString& BookmarkX, 
	double& TimeX,
	const TCHAR* TimeName,
	const FMemoryExporter& Exporter)
{
	if (RulesUsingTimeX.Contains(RuleEnumerator))
	{
		if (BookmarkX.IsEmpty() && TimeX < 0.0)
		{
			UE_LOG(LogMemoryCommandParser, Error, 
				TEXT("Time%s must be specified using either -Bookmark%s=<a bookmark name> or -Time%s=<a real positive number in seconds>"),
				TimeName, TimeName, TimeName);
			return false;
		}
		if (!BookmarkX.IsEmpty() && TimeX >= 0.0)
		{
			UE_LOG(LogMemoryCommandParser, Error, TEXT("Cannot specify both -Bookmark%s= and -Time%s=. Choose one."),
				TimeName, TimeName);
			return false;
		}
		// Only when a bookmark has been provided, then lookup the Timestamp
		if (!BookmarkX.IsEmpty() && !Exporter.FindBookmarkByName(BookmarkX, TimeX))
		{
			UE_LOG(LogMemoryCommandParser, Error, TEXT("Bookmark '%s' not found, please re-run trace with valid bookmark name"), *BookmarkX);
			return false;
		}
	}

	return true;
}

// Certain rules need specific TimeX (Where X=A,B,C or D).
// Since only one rule is implemented so far (AaBCf), the following functions
// will serve for devs to add the rules they find using Time A,B,C or D.
// As more rules are introduced in AllocationsProvider.h, they should be specified in these groups.

const TSet<FMemoryExportCommandParser::QueryRule> FMemoryExportCommandParser::RulesUsingTimeA()
{
	static const TSet<QueryRule> Rules =
	{
		QueryRule::aAf, QueryRule::afA, QueryRule::Aaf, QueryRule::aAfB,
		QueryRule::AaBf, QueryRule::aAfaBf, QueryRule::AfB, QueryRule::AaB,
		QueryRule::AafB, QueryRule::aABf, QueryRule::AaBCf, QueryRule::AaBfC,
		QueryRule::aABfC, QueryRule::AaBCfD, QueryRule::AoB, QueryRule::AiB
	}; // TimeA is used in all rules

	return Rules;
}

const TSet<FMemoryExportCommandParser::QueryRule> FMemoryExportCommandParser::RulesUsingTimeB()
{
	static const TSet<QueryRule> Rules =
	{
		QueryRule::aAfB, QueryRule::AaBf, QueryRule::aAfaBf, QueryRule::AfB, QueryRule::AaB,
		QueryRule::AafB, QueryRule::aABf, QueryRule::AaBCf, QueryRule::AaBfC, QueryRule::aABfC,
		QueryRule::AaBCfD, QueryRule::AoB, QueryRule::AiB
	};
	return Rules;
}

const TSet<FMemoryExportCommandParser::QueryRule> FMemoryExportCommandParser::RulesUsingTimeC()
{
	static const TSet<QueryRule> Rules =
	{
		QueryRule::AaBCf, QueryRule::AaBfC, QueryRule::aABfC, QueryRule::AaBCfD
	};
	return Rules;
}

const TSet<FMemoryExportCommandParser::QueryRule> FMemoryExportCommandParser::RulesUsingTimeD()
{
	static const TSet<QueryRule> Rules =
	{
		QueryRule::AaBCfD
	};
	return Rules;
}

const TMap<FString, FMemoryExportCommandParser::QueryRule> FMemoryExportCommandParser::QueryRuleMap()
{
	static const TMap<FString, QueryRule> Map =
	{
		{ TEXT("aAf"),     QueryRule::aAf },
		{ TEXT("afA"),     QueryRule::afA },
		{ TEXT("Aaf"),     QueryRule::Aaf },
		{ TEXT("aAfB"),    QueryRule::aAfB },
		{ TEXT("AaBf"),    QueryRule::AaBf },
		{ TEXT("aAfaBf"),  QueryRule::aAfaBf },
		{ TEXT("AfB"),     QueryRule::AfB },
		{ TEXT("AaB"),     QueryRule::AaB },
		{ TEXT("AafB"),    QueryRule::AafB },
		{ TEXT("aABf"),    QueryRule::aABf },
		{ TEXT("AaBCf"),   QueryRule::AaBCf },
		{ TEXT("AaBfC"),   QueryRule::AaBfC },
		{ TEXT("aABfC"),   QueryRule::aABfC },
		{ TEXT("AaBCfD"),  QueryRule::AaBCfD },
		{ TEXT("AoB"),     QueryRule::AoB },
		{ TEXT("AiB"),     QueryRule::AiB }
	};
	return Map;
}

} // namespace UE::Insights::MemoryProfiler
