// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/RingBuffer.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"

#include "KPIValue.generated.h"

/** One value written to a KPI. */
struct FKPIHistorySample
{
	/** FPlatformTime::Seconds() when the value was written */
	double Time = 0.0;
	float Value = 0.0f;
};

/** The most recent values written to a KPI, oldest first. */
class FKPIHistory
{
public:
	FKPIHistory(int32 InCapacity, float InSampleIntervalSeconds);

	void Add(double Time, float Value);

	const TRingBuffer<FKPIHistorySample>& GetSamples() const { return Samples; }
	int32 GetCapacity() const { return Capacity; }
	void SetCapacity(int32 InCapacity);

	/** Seconds between two values of the KPI. */
	float GetSampleIntervalSeconds() const { return SampleIntervalSeconds; }
	void SetSampleIntervalSeconds(float InSampleIntervalSeconds);

	/** Number of values recorded so far, including the ones dropped once the history is full. */
	uint64 GetNumRecorded() const { return NumRecorded; }

private:
	TRingBuffer<FKPIHistorySample> Samples;
	int32 Capacity = 1;
	float SampleIntervalSeconds = 1.0f;
	uint64 NumRecorded = 0;
};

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

	static constexpr int32 DefaultHistoryCapacity = 600;

	EState				GetState() const;
	void				SetValue(float Value);
	void				SetValue(float Value, double Time);
	/** Evaluates the current value again without recording it, e.g. after a threshold change. */
	void				Evaluate();
	/** Starts or stops recording the values of this KPI, written every SampleIntervalSeconds. */
	void				SetUseHistory(bool bUseHistory, float SampleIntervalSeconds, int32 Capacity = DefaultHistoryCapacity);
	TSharedPtr<const FKPIHistory> GetHistory() const { return History; }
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

private:
	/** Values written while the history is on, shared by the copies of this KPI value. */
	TSharedPtr<FKPIHistory>	History;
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
	bool							SetKPIValue(FGuid Id, float CurrentValue, double Time);
	/** Debug: replaces every value written to a KPI with this one, until it is reset. */
	bool							SetKPIValueOverride(FGuid Id, TOptional<float> OverrideValue);
	bool							SetKPIThreshold(FGuid Id, float ThresholdValue);
	bool							SetKPIEnabled(FGuid Id, bool bEnabled);
	bool							SetKPIUseHistory(FGuid Id, bool bUseHistory, float SampleIntervalSeconds, int32 Capacity = FKPIValue::DefaultHistoryCapacity);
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
	TMap<FGuid, float>				ValueOverrides;
	FKPIProfiles					Profiles;
	FKPIHints						Hints;

	mutable FKPIEnabledChangedEvent	OnKPIEnabledChanged;
};

