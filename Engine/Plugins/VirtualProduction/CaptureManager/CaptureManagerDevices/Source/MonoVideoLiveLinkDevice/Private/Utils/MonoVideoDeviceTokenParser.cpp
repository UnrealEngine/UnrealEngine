// Copyright Epic Games, Inc. All Rights Reserved.

#include "MonoVideoDeviceTokenParser.h"

#include "Containers/Map.h"
#include "Containers/Array.h"
#include "Containers/StringView.h"

const FString FMonoVideoDeviceTokenParser::SlateNameToken = TEXT("{SlateName}");
const FString FMonoVideoDeviceTokenParser::TakeNumberToken = TEXT("{TakeNumber}");
const FString FMonoVideoDeviceTokenParser::UserIDToken = TEXT("{UserId}");
const FString FMonoVideoDeviceTokenParser::AnyToken = TEXT("{Any}");

namespace UE::MonoVideoLiveLinkDevice::Private
{

static const TArray<FString::ElementType> Delimiters =
{
	'-',
	'_',
	'.'
};

TOptional<FString::ElementType> FindDelimiter(const FString& InFileName)
{
	for (const FString::ElementType Character : InFileName)
	{
		if (Delimiters.Contains(Character))
		{
			return Character;
		}
	}

	return {};
}

}

FMonoVideoDeviceTokenParser::FMonoVideoDeviceTokenParser(const FString& InFormat, const FString& InFormattedValue)
	: Format(InFormat)
	, FormattedValue(InFormattedValue)
{
}

bool FMonoVideoDeviceTokenParser::Parse()
{
	TOptional<FString::ElementType> Delimiter = UE::MonoVideoLiveLinkDevice::Private::FindDelimiter(Format);

	TOptional<FComponentValueMap> ComponentValueMap;
	if (Delimiter.IsSet())
	{
		ComponentValueMap = ParseWithDelimiter(Delimiter.GetValue());
	}
	else
	{
		ComponentValueMap = ParseWithoutDelimiter();
	}

	if (!ComponentValueMap.IsSet())
	{
		return false;
	}

	return DetermineValues(MoveTemp(ComponentValueMap.GetValue()));
}

TOptional<FMonoVideoDeviceTokenParser::FComponentValueMap> FMonoVideoDeviceTokenParser::ParseWithDelimiter(FString::ElementType InDelimiter) const
{
	TArray<FString> FileNameFormatComponents;

	FString Delimiter;
	Delimiter.AppendChar(InDelimiter);

	Format.ParseIntoArray(FileNameFormatComponents, *Delimiter);

	if (FileNameFormatComponents.IsEmpty())
	{
		return {};
	}

	TArray<FString> FileNameComponents;
	FormattedValue.ParseIntoArray(FileNameComponents, *Delimiter);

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

TOptional<FMonoVideoDeviceTokenParser::FComponentValueMap> FMonoVideoDeviceTokenParser::ParseWithoutDelimiter() const
{
	FComponentValueMap ComponentValueMap;
	ComponentValueMap.Add(Format, FormattedValue);

	return ComponentValueMap;
}

bool FMonoVideoDeviceTokenParser::DetermineValues(FComponentValueMap InComponentValueMap)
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

	if (const FString* MaybeUserId = InComponentValueMap.Find(UserIDToken))
	{
		UserId = *MaybeUserId;
		InComponentValueMap.Remove(UserIDToken);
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

FString FMonoVideoDeviceTokenParser::GetSlateName() const
{
	return SlateName;
}

int32 FMonoVideoDeviceTokenParser::GetTakeNumber() const
{
	return TakeNumber;
}

FString FMonoVideoDeviceTokenParser::GetUserId() const
{
	return UserId;
}
