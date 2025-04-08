// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/VideoDeviceTokenParser.h"

#include "Containers/Map.h"
#include "Containers/Array.h"
#include "Containers/StringView.h"

const FString FVideoDeviceTokenParser::SlateNameToken = TEXT("{SlateName}");
const FString FVideoDeviceTokenParser::TakeNumberToken = TEXT("{TakeNumber}");
const FString FVideoDeviceTokenParser::NameToken = TEXT("{Name}");
const FString FVideoDeviceTokenParser::AnyToken = TEXT("{Any}");

namespace UE::VideoLiveLinkDevice::Private
{

TOptional<FString::ElementType> FindDelimiter(const FString& InFileName, const TArray<FString::ElementType>& InDelimiters)
{
	for (const FString::ElementType Character : InFileName)
	{
		if (InDelimiters.Contains(Character))
		{
			return Character;
		}
	}

	return {};
}

}

FVideoDeviceTokenParser::FVideoDeviceTokenParser(const FString& InFormat, const FString& InFormattedValue, const TArray<FString::ElementType>& InDelimiters)
	: Format(InFormat)
	, FormattedValue(InFormattedValue)
	, Delimiters(InDelimiters)
{
}

bool FVideoDeviceTokenParser::Parse()
{
	TOptional<FString::ElementType> Delimiter = UE::VideoLiveLinkDevice::Private::FindDelimiter(Format, Delimiters);

	TOptional<FComponentValueMap> ComponentValueMap;
	if (Delimiter.IsSet())
	{
		ComponentValueMap = ParseWithDelimiters();
	}
	else
	{
		ComponentValueMap = ParseWithoutDelimiters();
	}

	if (!ComponentValueMap.IsSet())
	{
		return false;
	}

	return DetermineValues(MoveTemp(ComponentValueMap.GetValue()));
}

TOptional<FVideoDeviceTokenParser::FComponentValueMap> FVideoDeviceTokenParser::ParseWithDelimiters() const
{
	TArray<FString> FileNameFormatComponents = ParseWithDelimiters(Format);

	if (FileNameFormatComponents.IsEmpty())
	{
		return {};
	}

	TArray<FString> FileNameComponents = ParseWithDelimiters(FormattedValue);

	if (FileNameComponents.IsEmpty())
	{
		return {};
	}

	if (FileNameFormatComponents.Num() != FileNameComponents.Num())
	{
		return {};
	}

	FComponentValueMap ComponentValueMap;
	for (int32 Index = 0; Index < FileNameComponents.Num(); ++Index)
	{
		ComponentValueMap.Add(FileNameFormatComponents[Index], FileNameComponents[Index]);
	}

	return ComponentValueMap;
}

TArray<FString> FVideoDeviceTokenParser::ParseWithDelimiters(FString InString, int32 InDelimiterIndex) const
{
	TArray<FString> Result;
	if (InDelimiterIndex >= Delimiters.Num())
	{
		Result.Add(InString);
		return Result;
	}

	FString Delimiter;
	Delimiter.AppendChar(Delimiters[InDelimiterIndex]);

	TArray<FString> HalfwaySplitComponents;

	InString.ParseIntoArray(HalfwaySplitComponents, *Delimiter);

	for (const FString& Component : HalfwaySplitComponents)
	{
		for (const FString& Part : ParseWithDelimiters(Component, ++InDelimiterIndex))
		{
			Result.Add(Part);
		}
	}
	
	return Result;
}


TOptional<FVideoDeviceTokenParser::FComponentValueMap> FVideoDeviceTokenParser::ParseWithoutDelimiters() const
{
	FComponentValueMap ComponentValueMap;
	ComponentValueMap.Add(Format, FormattedValue);

	return ComponentValueMap;
}

bool FVideoDeviceTokenParser::DetermineValues(FComponentValueMap InComponentValueMap)
{
	if (const FString* MaybeSlateName = InComponentValueMap.Find(SlateNameToken))
	{
		SlateName = *MaybeSlateName;
		InComponentValueMap.Remove(SlateNameToken);
	}

	if (const FString* MaybeTakeNumber = InComponentValueMap.Find(TakeNumberToken))
	{
		TakeNumber = FCString::Atoi(**MaybeTakeNumber);
		InComponentValueMap.Remove(TakeNumberToken);
	}

	if (const FString* MaybeName = InComponentValueMap.Find(NameToken))
	{
		Name = *MaybeName;
		InComponentValueMap.Remove(NameToken);
	}

	InComponentValueMap.Remove(AnyToken);

	for (const TPair<FString, FString>& AdditionalComponentValue : InComponentValueMap)
	{
		if (AdditionalComponentValue.Key != AdditionalComponentValue.Value)
		{
			return false;
		}
	}

	return true;
}

FString FVideoDeviceTokenParser::GetSlateName() const
{
	return SlateName;
}

int32 FVideoDeviceTokenParser::GetTakeNumber() const
{
	return TakeNumber;
}

FString FVideoDeviceTokenParser::GetName() const
{
	return Name;
}
