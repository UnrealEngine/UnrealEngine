// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceServices
#include "TraceServices/Model/AllocationsProvider.h"
#include "TraceServices/Model/Memory.h"

// ViewModels
#include "ViewModels/MemoryExporter.h"


namespace UE::Insights::MemoryProfiler
{
DECLARE_LOG_CATEGORY_EXTERN(LogMemoryCommandParser, Log, All);

class FMemoryExportCommandParser
{
typedef TraceServices::IAllocationsProvider::EQueryRule QueryRule;

public:
	FMemoryExportCommandParser();
	~FMemoryExportCommandParser() {}

	bool ParseParameters(const TCHAR* Cmd, FOutputDevice& Ar);
	bool ValidateParameters(const FMemoryExporter& Exporter);

	// Getters
	const FString& GetRuleName() const { return Rule; }
	const QueryRule GetRuleEnum() const { return RuleEnum; }
	const FString& GetOutputPathName() const { return OutputPath;  }
	const FString& GetBookmarkA() const { return BookmarkA; }
	const FString& GetBookmarkB() const { return BookmarkB; }
	const FString& GetBookmarkC() const { return BookmarkC; }
	const FString& GetBookmarkD() const { return BookmarkD; }
	double GetTimeA() const { return TimeA; }
	double GetTimeB() const { return TimeB; }
	double GetTimeC() const { return TimeC; }
	double GetTimeD() const { return TimeD; }
	int32 GetMaxResults() const { return MaxResults; }
	const FString& GetColumns() const { return Columns; }


private:
	bool ValidTimeParameters(QueryRule RuleEnumerator,
		const TSet<QueryRule>& RulesUsingTime,
		const FString& Bookmark,
		double& Time,
		const TCHAR* TimeName,
		const FMemoryExporter& Exporter);

	static const TSet<QueryRule> RulesUsingTimeA();
	static const TSet<QueryRule> RulesUsingTimeB();
	static const TSet<QueryRule> RulesUsingTimeC();
	static const TSet<QueryRule> RulesUsingTimeD();
	static const TMap<FString, QueryRule> QueryRuleMap();

private:
	FString Rule;
	QueryRule RuleEnum;
	FString OutputPath;
	FString BookmarkA, BookmarkB, BookmarkC, BookmarkD;
	double TimeA, TimeB, TimeC, TimeD;
	int32 MaxResults;
	FString Columns;

		

};

} // namespace UE::Insights::MemoryProfiler