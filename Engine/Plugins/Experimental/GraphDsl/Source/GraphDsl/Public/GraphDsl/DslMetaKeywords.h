// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GraphDsl/DslForm.h"
#include "Math/IntPoint.h"

/**
 * Defines shared ':!' metadata and value coercion. Invalid advisory values and unsupported
 * keywords produce warnings and are ignored; invalid semantic values fail. The service consumes
 * :!id and :!delete before Lower. Only :!pos can be applied as an isolated metadata edit.
 */
namespace UE::GraphDsl::Meta
{
	inline constexpr const TCHAR* PosToken = TEXT(":!pos");
	inline constexpr const TCHAR* PinnedToken = TEXT(":!pinned");
	inline constexpr const TCHAR* EventToken = TEXT(":!event");
	inline constexpr const TCHAR* ClassToken = TEXT(":!class");
	inline constexpr const TCHAR* IdToken = TEXT(":!id");
	inline constexpr const TCHAR* DeleteToken = TEXT(":!delete");
	inline constexpr const TCHAR* LabelToken = TEXT(":!label");
	inline constexpr const TCHAR* VersionToken = TEXT(":!version");
	inline constexpr const TCHAR* EnabledToken = TEXT(":!enabled");

	enum class EDslMetaKeyword : uint8
	{
		Pos,
		Pinned,
		Event,
		Class,
		Id,
		Delete,
		Label,
		Version,
		Enabled,
	};

	struct FDslMetaKeywordDesc
	{
		EDslMetaKeyword Keyword;
		const TCHAR* Name;
		const TCHAR* Token;
		// Advisory keywords warn and drop on malformed values; semantic keywords fail.
		bool bAdvisory;
		// Stripped by the service before domains see the forms, such as :!id.
		bool bServiceOwned;
		// Human-readable value syntax used in documentation and diagnostics.
		const TCHAR* ValueShapeDoc;
	};

	// Returns the complete table of recognized metadata keywords.
	GRAPHDSL_API TConstArrayView<FDslMetaKeywordDesc> GetMetaKeywordTable();

	// Looks up the name after ':!' case-insensitively.
	GRAPHDSL_API const FDslMetaKeywordDesc* FindMetaKeyword(const FString& MetaName);

	// Values collected from valid metadata pairs.
	struct FDslMetaValues
	{
		TOptional<FIntPoint> Pos;
		TOptional<bool> Pinned;
		TOptional<FString> EventName;
		TOptional<FString> DeclaringClassPath;
		TOptional<FString> Label;
		TOptional<FString> Version;
		TOptional<bool> Enabled;
	};

	enum class EDslMetaExtract : uint8
	{
		Applied,
		// Dropped with canonical warning text in OutIssue.
		Ignored,
		// Malformed semantic value with canonical error text in OutIssue.
		Error,
	};

	/** Coerces one pair against the supplied capability list. OutIssue contains the canonical
	 * diagnostic for Ignored and Error. */
	GRAPHDSL_API EDslMetaExtract ExtractPair(
		const FString& MetaName, const FDslForm& Value, const TArray<FString>& Supported,
		FDslMetaValues& OutValues, FString& OutIssue);

	// Appends the exact position retained by session baselines.
	GRAPHDSL_API void AppendPos(TArray<FDslForm>& Items, const FIntPoint& Pos);

	// Appends ':!pinned true'; false is implicit.
	GRAPHDSL_API void AppendPinned(TArray<FDslForm>& Items);

	// Appends ':!event EventName'.
	GRAPHDSL_API void AppendEvent(TArray<FDslForm>& Items, const FString& EventName);

	// Appends the declaring class that disambiguates a node type.
	GRAPHDSL_API void AppendClass(TArray<FDslForm>& Items, const FString& ClassPath);

	// Appends the entry-local statement label that (goto ...) forms target.
	GRAPHDSL_API void AppendLabel(TArray<FDslForm>& Items, const FString& Label);

	// Appends ':!version "1.3"' pinning an asset version that differs from the exposed one.
	GRAPHDSL_API void AppendVersion(TArray<FDslForm>& Items, const FString& Version);

	// Appends ':!enabled false'; true is implicit.
	GRAPHDSL_API void AppendEnabledFalse(TArray<FDslForm>& Items);
}
