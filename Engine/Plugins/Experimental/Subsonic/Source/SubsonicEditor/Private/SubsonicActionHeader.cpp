// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicActionHeader.h"

#include "Algo/AnyOf.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic::Editor::ActionHeader
{
	const FName TypeArgument = "Type";

	namespace ActionHeaderPrivate
	{
		void AddWords(TArray<FSegment>& OutSegments, FStringView Words)
		{
			const FStringView TrimmedWords = Words.TrimStartAndEnd();
			if (!TrimmedWords.IsEmpty())
			{
				OutSegments.Add({ .Text = FText::FromString(FString(TrimmedWords)) });
			}
		}

		bool IsHandleMember(const UScriptStruct& ActionStruct, FName Path)
		{
			return Algo::AnyOf(AudioHandleTypes::FindAudioHandleSlots(ActionStruct), [Path](const AudioHandleTypes::FAudioHandleSlot& Slot)
			{
				return Slot.MemberPath == Path;
			});
		}
	} // namespace ActionHeaderPrivate

	TArray<FSegment> ParseFormat(const FText& Format)
	{
		using namespace ActionHeaderPrivate;

		const FString& FormatString = Format.ToString();
		const FStringView FormatView = FormatString;

		TArray<FSegment> Segments;
		int32 WordsStart = 0;
		while (WordsStart < FormatView.Len())
		{
			const int32 OpenIndex = FormatString.Find(TEXT("{"), ESearchCase::CaseSensitive, ESearchDir::FromStart, WordsStart);
			const int32 CloseIndex = OpenIndex == INDEX_NONE ? INDEX_NONE : FormatString.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, OpenIndex + 1);
			if (CloseIndex == INDEX_NONE)
			{
				break;
			}

			AddWords(Segments, FormatView.Mid(WordsStart, OpenIndex - WordsStart));

			const FStringView Argument = FormatView.Mid(OpenIndex + 1, CloseIndex - OpenIndex - 1).TrimStartAndEnd();
			if (!Argument.IsEmpty())
			{
				Segments.Add({ .Argument = FName(Argument) });
			}

			WordsStart = CloseIndex + 1;
		}

		AddWords(Segments, FormatView.Mid(WordsStart));
		return Segments;
	}

	TArray<FSegment> GetSegments(const UScriptStruct& ActionStruct, const Core::FSubsonicEventActionBase& Action)
	{
		const FText Format = Action.GetHeaderFormat();

		TArray<FSegment> Segments;
		if (Format.IsEmpty())
		{
			Segments.Add({ .Argument = TypeArgument });
		}
		else
		{
			Segments = ParseFormat(Format);
		}

		for (const AudioHandleTypes::FAudioHandleSlot& Slot : AudioHandleTypes::FindUsedAudioHandleSlots(ActionStruct, Action))
		{
			const bool bIsPlaced = Algo::AnyOf(Segments, [&Slot](const FSegment& Segment)
			{
				return Segment.Argument == Slot.MemberPath;
			});
			if (!bIsPlaced)
			{
				Segments.Add({ .Argument = Slot.MemberPath });
			}
		}

		return Segments;
	}

	EArgumentKind GetArgumentKind(const UScriptStruct& ActionStruct, const void* ActionMemory, FName Path)
	{
		using namespace ActionHeaderPrivate;

		if (IsHandleMember(ActionStruct, Path))
		{
			return EArgumentKind::Handle;
		}

		const FProperty* Property = Core::BindingUtils::ResolvePropertyByPath(ActionMemory, &ActionStruct, Path).Property;
		if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
		{
			Property = SetProperty->ElementProp;
		}

		return CastField<FObjectPropertyBase>(Property) ? EArgumentKind::Asset : EArgumentKind::None;
	}
} // namespace UE::Subsonic::Editor::ActionHeader
