// Copyright Epic Games, Inc. All Rights Reserved.

#include "Properties/PropertyAnimatorTextResolver.h"

#include "Characters/Text3DCharacterBase.h"
#include "Misc/EnumerateRange.h"
#include "Presets/PropertyAnimatorCorePresetArchive.h"
#include "Text3DComponent.h"

void UPropertyAnimatorTextResolver::SetUnit(EPropertyAnimatorTextResolverRangeUnit InUnit)
{
	Unit = InUnit;
}

void UPropertyAnimatorTextResolver::SetStart(float InRangeStart)
{
	Start = FMath::Clamp(InRangeStart, 0, 100);
}

void UPropertyAnimatorTextResolver::SetEnd(float InRangeEnd)
{
	End = FMath::Clamp(InRangeEnd, 0, 100);
}

void UPropertyAnimatorTextResolver::SetOffset(float InRangeOffset)
{
	Offset = InRangeOffset;
}

void UPropertyAnimatorTextResolver::SetCharacterStartIndex(int32 InRangeStart)
{
	CharacterStartIndex = FMath::Max(InRangeStart, 0);
}

void UPropertyAnimatorTextResolver::SetCharacterEndIndex(int32 InRangeEnd)
{
	CharacterEndIndex = FMath::Max(InRangeEnd, 0);
}

void UPropertyAnimatorTextResolver::SetCharacterOffsetIndex(int32 InRangeOffset)
{
	CharacterOffsetIndex = InRangeOffset;
}

void UPropertyAnimatorTextResolver::SetWordStartIndex(int32 InRangeStart)
{
	WordStartIndex = FMath::Max(InRangeStart, 0);
}

void UPropertyAnimatorTextResolver::SetWordEndIndex(int32 InRangeEnd)
{
	WordEndIndex = FMath::Max(InRangeEnd, 0);
}

void UPropertyAnimatorTextResolver::SetWordOffsetIndex(int32 InRangeOffset)
{
	WordOffsetIndex = InRangeOffset;
}

void UPropertyAnimatorTextResolver::SetDirection(EPropertyAnimatorTextResolverRangeDirection InDirection)
{
	Direction = InDirection;
}

bool UPropertyAnimatorTextResolver::FixUpProperty(FPropertyAnimatorCoreData& InOldProperty)
{
	if (InOldProperty.GetPropertyResolver() != this)
	{
		return false;
	}

	TSet<FPropertyAnimatorCoreData> TemplateProperties;
	const TArray<FName> SearchPaths = InOldProperty.GetChainPropertyNames();
	GetTemplateProperties(InOldProperty.GetOwningActor(), TemplateProperties, &SearchPaths);

	if (TemplateProperties.Num() != 1)
	{
		return false;
	}

	FPropertyAnimatorCoreData TemplateProperty = TemplateProperties.Array()[0];
	if (TemplateProperty == InOldProperty)
	{
		return false;
	}

	InOldProperty = TemplateProperty;
	return true;
}

void UPropertyAnimatorTextResolver::GetTemplateProperties(UObject* InContext, TSet<FPropertyAnimatorCoreData>& OutProperties, const TArray<FName>* InSearchPath)
{
	const AActor* Actor = Cast<AActor>(InContext);
	if (!Actor)
	{
		return;
	}

	UText3DComponent* TextComponent = Actor->FindComponentByClass<UText3DComponent>();
	if (!TextComponent)
	{
		return;
	}

	TArray<FPropertyAnimatorCoreData> TemplateProperties;

	FProperty* RelativeLocation = FindFProperty<FProperty>(UText3DCharacterBase::StaticClass(), UText3DCharacterBase::GetRelativeLocationPropertyName());
	FPropertyAnimatorCoreData RelativeLocationProperty(TextComponent, RelativeLocation, nullptr, GetClass());
	TemplateProperties.Add(RelativeLocationProperty);

	FProperty* RelativeRotation = FindFProperty<FProperty>(UText3DCharacterBase::StaticClass(), UText3DCharacterBase::GetRelativeRotationPropertyName());
	FPropertyAnimatorCoreData RelativeRotationProperty(TextComponent, RelativeRotation, nullptr, GetClass());
	TemplateProperties.Add(RelativeRotationProperty);

	FProperty* RelativeScale = FindFProperty<FProperty>(UText3DCharacterBase::StaticClass(), UText3DCharacterBase::GetRelativeScalePropertyName());
	FPropertyAnimatorCoreData RelativeScaleProperty(TextComponent, RelativeScale, nullptr, GetClass());
	TemplateProperties.Add(RelativeScaleProperty);

	if (!InSearchPath || InSearchPath->IsEmpty())
	{
		OutProperties.Append(TemplateProperties);
		return;
	}

	while (!TemplateProperties.IsEmpty())
	{
		FPropertyAnimatorCoreData TemplateProperty = TemplateProperties.Pop();
		const TArray<FName> ChainPropertyNames = TemplateProperty.GetChainPropertyNames();
		for (TConstEnumerateRef<FName> TemplatePathPart : EnumerateRange(ChainPropertyNames))
		{
			if (!InSearchPath->IsValidIndex(TemplatePathPart.GetIndex()))
			{
				break;
			}

			const FName& SearchPathPart = (*InSearchPath)[TemplatePathPart.GetIndex()];
			if (SearchPathPart != (*TemplatePathPart))
			{
				break;
			}

			if (ChainPropertyNames.Num() < InSearchPath->Num())
			{
				int32 DepthSearch = InSearchPath->Num() - ChainPropertyNames.Num();
				TemplateProperties.Append(TemplateProperty.GetChildrenProperties(DepthSearch));
				break;
			}

			if (TemplatePathPart.GetIndex() == InSearchPath->Num() - 1)
			{
				OutProperties.Add(TemplateProperty);
				break;
			}
		}
	}
}

void UPropertyAnimatorTextResolver::ResolveProperties(const FPropertyAnimatorCoreData& InTemplateProperty, TArray<FPropertyAnimatorCoreData>& OutProperties, bool bInForEvaluation)
{
	if (!InTemplateProperty.IsResolvable())
	{
		return;
	}

	const UText3DComponent* TextComponent = Cast<UText3DComponent>(InTemplateProperty.GetOwningComponent());
	if (!TextComponent)
	{
		return;
	}

	const TArray<FProperty*> ChainProperties = InTemplateProperty.GetChainProperties();

	// Gather each character in the text
	for (int32 CharacterIndex = 0; CharacterIndex < TextComponent->GetCharacterCount(); CharacterIndex++)
	{
		UText3DCharacterBase* Character = TextComponent->GetCharacter(CharacterIndex);

		if (!Character)
		{
			continue;
		}

		FPropertyAnimatorCoreData CharacterProperty(Character, ChainProperties);
		OutProperties.Add(CharacterProperty);
	}

	if (!bInForEvaluation || OutProperties.IsEmpty())
	{
		return;
	}

	const int32 MaxIndex = OutProperties.Num();
	int32 BeginIndex = 0;
	int32 EndIndex = 0;

	switch (Unit)
	{
		case EPropertyAnimatorTextResolverRangeUnit::Percentage:
		{
			float StartPercentage = Start / 100.f;
			float EndPercentage = End / 100.f;
			float OffsetPercentage = Offset / 100.f;

			if (Direction == EPropertyAnimatorTextResolverRangeDirection::RightToLeft)
			{
				const float Temp = 1.f - StartPercentage;
				StartPercentage = 1.f - EndPercentage;
				EndPercentage = Temp;
				OffsetPercentage *= -1;
			}

			BeginIndex = StartPercentage * MaxIndex + OffsetPercentage * MaxIndex;
			EndIndex = EndPercentage * MaxIndex + OffsetPercentage * MaxIndex;
		}
		break;

		case EPropertyAnimatorTextResolverRangeUnit::Character:
		{
			int32 CharacterStart = CharacterStartIndex;
			int32 CharacterEnd = CharacterEndIndex;
			int32 CharacterOffset = CharacterOffsetIndex;

			if (Direction == EPropertyAnimatorTextResolverRangeDirection::RightToLeft)
			{
				const int32 Temp = MaxIndex - CharacterStart;
				CharacterStart = MaxIndex - CharacterEnd;
				CharacterEnd = Temp;
				CharacterOffset *= -1;
			}

			BeginIndex = CharacterStart + CharacterOffset;
			EndIndex = CharacterEnd + CharacterOffset;
		}
		break;

		case EPropertyAnimatorTextResolverRangeUnit::Word:
		{
			const FText3DStatistics& TextStats = TextComponent->GetStatistics();

			if (TextStats.Words.IsEmpty())
			{
				break;
			}

			const int32 WordCount = TextStats.Words.Num();
			int32 WordStart = WordStartIndex;
			int32 WordEnd = WordEndIndex;
			int32 WordOffset = WordOffsetIndex;

			if (Direction == EPropertyAnimatorTextResolverRangeDirection::RightToLeft)
			{
				const int32 Temp = WordCount - WordStart;
				WordStart = WordCount - WordEnd;
				WordEnd = Temp;
				WordOffset *= -1;
			}

			if (WordStart != WordEnd)
			{
				WordStart += WordOffset;
				WordEnd += WordOffset - 1;

				if (TextStats.Words.IsValidIndex(WordStart))
				{
					BeginIndex = TextStats.Words[WordStart].RenderRange.BeginIndex;
				}

				if (TextStats.Words.IsValidIndex(WordEnd))
				{
					EndIndex = TextStats.Words[WordEnd].RenderRange.EndIndex;
				}
				else if (WordEnd >= WordCount && WordStart < WordCount)
				{
					EndIndex = TextStats.Words.Last().RenderRange.EndIndex;
				}
			}
		}
		break;
	}

	if (EndIndex < 0 || BeginIndex > EndIndex || BeginIndex == EndIndex || BeginIndex > MaxIndex)
	{
		OutProperties.Empty();
		return;
	}

	// Remove at the end
	if (EndIndex < MaxIndex)
	{
		OutProperties.RemoveAt(EndIndex, MaxIndex - EndIndex);
	}

	// Remove at the start
	if (BeginIndex > 0 && BeginIndex <= MaxIndex)
	{
		OutProperties.RemoveAt(0, BeginIndex);
	}
}

bool UPropertyAnimatorTextResolver::ImportPreset(const UPropertyAnimatorCorePresetBase* InPreset, const TSharedRef<FPropertyAnimatorCorePresetArchive>& InValue)
{
	if (Super::ImportPreset(InPreset, InValue) && InValue->IsObject())
	{
		const TSharedPtr<FPropertyAnimatorCorePresetObjectArchive> ResolverArchive = InValue->AsMutableObject();

		uint64 UnitValue = static_cast<uint64>(Unit);
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Unit), UnitValue);
		SetUnit(static_cast<EPropertyAnimatorTextResolverRangeUnit>(UnitValue));

		double StartValue = Start;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Start), StartValue);
		SetStart(StartValue);

		double EndValue = End;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, End), EndValue);
		SetEnd(EndValue);

		double OffsetValue = Offset;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Offset), OffsetValue);
		SetOffset(OffsetValue);

		int64 CharStartIndexValue = CharacterStartIndex;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, CharacterStartIndex), CharStartIndexValue);
		SetCharacterStartIndex(CharStartIndexValue);

		int64 CharEndIndexValue = CharacterEndIndex;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, CharacterEndIndex), CharEndIndexValue);
		SetCharacterEndIndex(CharEndIndexValue);

		int64 CharOffsetIndexValue = CharacterOffsetIndex;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, CharacterOffsetIndex), CharOffsetIndexValue);
		SetCharacterOffsetIndex(CharOffsetIndexValue);

		int64 WordStartIndexValue = WordStartIndex;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, WordStartIndex), WordStartIndexValue);
		SetWordStartIndex(WordStartIndexValue);

		int64 WordEndIndexValue = WordEndIndex;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, WordEndIndex), WordEndIndexValue);
		SetWordEndIndex(WordEndIndexValue);

		int64 WordOffsetIndexValue = WordOffsetIndex;
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, WordOffsetIndex), WordOffsetIndexValue);
		SetWordOffsetIndex(WordOffsetIndexValue);

		uint64 DirectionValue = static_cast<uint64>(Direction);
		ResolverArchive->Get(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Direction), DirectionValue);
		SetDirection(static_cast<EPropertyAnimatorTextResolverRangeDirection>(WordOffsetIndexValue));

		return true;
	}

	return false;
}

bool UPropertyAnimatorTextResolver::ExportPreset(const UPropertyAnimatorCorePresetBase* InPreset, TSharedPtr<FPropertyAnimatorCorePresetArchive>& OutValue) const
{
	if (Super::ExportPreset(InPreset, OutValue) && OutValue->IsObject())
	{
		const TSharedPtr<FPropertyAnimatorCorePresetObjectArchive> ResolverArchive = OutValue->AsMutableObject();

		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Unit), static_cast<uint64>(Unit));
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Start), Start);
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, End), End);
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Offset), Offset);
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, CharacterStartIndex), static_cast<int64>(CharacterStartIndex));
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, CharacterEndIndex), static_cast<int64>(CharacterEndIndex));
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, CharacterOffsetIndex), static_cast<int64>(CharacterOffsetIndex));
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, WordStartIndex), static_cast<int64>(WordStartIndex));
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, WordEndIndex), static_cast<int64>(WordEndIndex));
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, WordOffsetIndex), static_cast<int64>(WordOffsetIndex));
		ResolverArchive->Set(GET_MEMBER_NAME_STRING_CHECKED(UPropertyAnimatorTextResolver, Direction), static_cast<uint64>(Direction));

		return true;
	}

	return false;
}
