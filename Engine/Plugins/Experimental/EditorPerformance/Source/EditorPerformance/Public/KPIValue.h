// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "KPIValue.generated.h"

class FKPIValue
{
public:
	DECLARE_DELEGATE_RetVal_OneParam(FText, FGetCustomDisplayValue, const float);

	enum ECompare : uint8
	{
		LessThan,
		LessThanOrEqual,
		GreaterThan,
		GreaterThanOrEqual,
	};

	enum EDisplayType : uint8
	{
		Number,
		Decimal,
		Seconds,
		Milliseconds,
		Minutes,
		Bytes,
		MegaBytes,
		GigaBytes,
		MegaBitsPerSecond,
		Percent,
		Custom
	};

	enum EState : uint8
	{
		NotSet,
		Good,
		Bad,
	};

	enum ESeverity : uint8
	{
		Minor,
		Major,
		Critical,
	};

	FKPIValue(FName NewCategory, FText NewDisplayCategory, FName NewName, FText NewDisplayName, FKPIValue::ESeverity NewSeverity, float NewInitialValue, TOptional<float> NewThresholdValue,
		FKPIValue::ECompare NewCompare = ECompare::LessThan, FKPIValue::EDisplayType NewDisplayType=EDisplayType::Number, FKPIValue::EState NewState=NotSet):
		Id(FGuid::NewGuid()),
		Category(NewCategory),
		DisplayCategory(NewDisplayCategory),
		Name(NewName),
		DisplayName(NewDisplayName),
		Severity(NewSeverity),
		CurrentValue(NewInitialValue),
		ThresholdValue(NewThresholdValue),
		State(NewState),
		Compare(NewCompare),
		DisplayType(NewDisplayType)	
	{
		Path = FName(FString::Printf(TEXT("%s_%s"), *Category.ToString(), *Name.ToString()).Replace(TEXT(" "), TEXT("_")));
	}

	FKPIValue()
	{}

	EState				GetState() const;
	void				SetValue(float Value);
	static FString		GetValueAsString(float Value, FKPIValue::EDisplayType Type, const FGetCustomDisplayValue& CustomDisplayValueGetter);
	static FString		GetComparisonAsString(FKPIValue::ECompare Compare);
	static FString		GetComparisonAsPrettyString(FKPIValue::ECompare Compare);
	static FString		GetDisplayTypeAsString(FKPIValue::EDisplayType Type);

	FGuid				Id;

	FName				Category;
	FText				DisplayCategory;

	FName				Name;
	FText				DisplayName;

	FName				Path;

	ESeverity			Severity;

	float				CurrentValue = 0;
	TOptional<float>	ThresholdValue;
	uint32				FailureCount = 0;
	bool				bEnabled = true;
	EState				State = EState::NotSet;
	ECompare			Compare = ECompare::LessThan;
	EDisplayType		DisplayType = EDisplayType::Number;
	FGetCustomDisplayValue	CustomDisplayValueGetter;

protected:
	void UpdateState();

};

typedef TMap<FGuid, FKPIValue> FKPIValues;

/**
 * The settings for a single KPI, read from the KPI Profile ini.
 * ex: Editor_Plugin_Count=(Threshold=(1500),bEnabled=(false))
 * Both fields are optional, so a profile can override the threshold alone, the flag alone, or both.
 */
USTRUCT()
struct FKPIProfileSettings
{
	GENERATED_BODY()

	/** Threshold override for the KPI */
	UPROPERTY()
	TOptional<float> Threshold;

	/** Whether the KPI is shown and reported */
	UPROPERTY()
	TOptional<bool> bEnabled;
};

typedef TMap<FGuid, FKPIProfileSettings> FKPIProfileEntries;

class FKPIProfile
{
public:
	FString				MapName=TEXT("");
	FKPIProfileEntries	KPISettings;
};

typedef TMap<FString, FKPIProfile> FKPIProfiles;

class FKPIHint
{
public:
	FGuid			Id;
	FText			Message;
	FString			DocumentationLink;
};

typedef TMap<FGuid, FKPIHint> FKPIHints;

class FKPIRegistry
{
public:

	FGuid							DeclareKPIValue(const FName Category, const FText DisplayCategory, const FName Name, const FText DisplayName, float InitialValue, TOptional<float> ThresholdValue, FKPIValue::ECompare Compare, FKPIValue::EDisplayType Type);
	FGuid							DeclareKPIValue(const FKPIValue& Value);
	bool							DeclareKPIHint(FGuid Id, const FText& HintMessage, const FString& DocumentationLink = FString());

	bool							SetKPIValue(FGuid Id, float CurrentValue);
	bool							SetKPIThreshold(FGuid Id, float ThresholdValue);
	bool							SetKPIEnabled(FGuid Id, bool bEnabled);
	bool							InvalidateKPIValue(FGuid Id);
	bool 							GetKPIValue(FGuid Id, FKPIValue& Result) const;
	bool 							GetKPIHint(FGuid Id, FKPIHint& Result) const;
	const FKPIValues&				GetKPIValues() const;
	const FKPIProfiles&				GetKPIProfiles() const;

	void							LoadKPIHints(const FString& HintSectionName, const FString& FileName);
	void							LoadKPIProfiles(const FString& ProfileSectionName, const FString& FileName);
	bool							ApplyKPIProfile(const FKPIProfile& Profile);

	DECLARE_EVENT_OneParam(FKPIRegistry, FKPIEnabledChangedEvent, FGuid);
	FKPIEnabledChangedEvent& GetOnKPIEnabledChanged() const
	{
		return OnKPIEnabledChanged;
	}

private:

	FKPIValues						Values;
	FKPIProfiles					Profiles;
	FKPIHints						Hints;

	mutable FKPIEnabledChangedEvent	OnKPIEnabledChanged;
};

