// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TagDefinition.h"
#include "SCFile.h"
#include "Internationalization/Regex.h"
#include "Misc/Optional.h"

class FTag;

DECLARE_MULTICAST_DELEGATE_OneParam(FTagUpdated, const FTag&)

enum class ETagState : uint8
{
	Unchecked = 0,
	Failed,
	Success
};

class FTag {
public:
	FTag(const FTagDefinition& def) : FTag(def, std::numeric_limits<size_t>::max())
	{}

	FTag(const FTagDefinition& def, size_t start);

	FTag(const FTag& InOther) : FTag(InOther.Definition, InOther.StartPos)
	{
		LastSize = InOther.LastSize;
		TagValues = InOther.TagValues;
		TagKeyValue = InOther.TagKeyValue;

		ValidationState = ETagState::Unchecked;
		bIsDirty = InOther.bIsDirty;
		OnTagUpdated = InOther.OnTagUpdated;
	}

	FTag(FTag && InOther) : FTag(InOther.Definition, InOther.StartPos)
	{
		LastSize = InOther.LastSize;
		TagValues = MoveTemp(InOther.TagValues);
		TagKeyValue = MoveTemp(InOther.TagKeyValue);

		ValidationState = ETagState::Unchecked;
		bIsDirty = MoveTemp(InOther.bIsDirty);
		OnTagUpdated = MoveTemp(InOther.OnTagUpdated);
	}

	FTag& operator=(const FTag& InOther) = delete;
	FTag& operator=(FTag&& InOther) = delete;

	FString GetFullTag() const;
	bool ParseTag(const FString& source);

	// True when StartPos/LastSize still point at this tag's text in the description.
	bool HasValidSpan(const FString& InDescription) const;
	
	void SetValues(const FString& valuesText);
	FString GetValuesText() const;

	void SetValues(const TArray<FString>& InValues); 
	void SetValues(TArray<FString>&& InValues );
	const TArray<FString> GetValues(bool bIncludeInactive = false) const;

	const FTagValidationConfig& GetCurrentValidationConfig(const TArray<FSCFileRef>& InDepotPaths) const;

	const ETagState GetTagState() const
	{
		return ValidationState;
	}

	void SetTagState(ETagState InState) const
	{
		ValidationState = InState;
	}

	bool IsEnabled() const
	{
		return StartPos != std::numeric_limits<size_t>::max();
	}

	FTagUpdated OnTagUpdated;

	bool bIsDirty = false;
	const FTagDefinition& Definition;
	size_t StartPos = std::numeric_limits<size_t>::max();
	size_t LastSize = std::numeric_limits<size_t>::max();
private:
	FString GetParsePattern() const;
	const FRegexPattern& GetCompiledParsePattern() const;

	// Does not broadcast; ParseTag decides that after it returns.
	void Reset()
	{
		ValidationState = ETagState::Unchecked;
		bIsDirty = false;
		StartPos = std::numeric_limits<size_t>::max();
		LastSize = std::numeric_limits<size_t>::max();
		TagValues.Empty();
	}

	mutable TOptional<FRegexPattern> CachedParsePattern;
	TArray<TCHAR const*> Delimiters;
	TArray<FString> SplittedDelims;
	TArray<FString> TagValues;
	FString TagKeyValue;
	mutable ETagState ValidationState;
};
