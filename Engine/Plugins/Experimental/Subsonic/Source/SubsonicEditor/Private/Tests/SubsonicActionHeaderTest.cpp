// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "CQTest.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicActionHeader.h"
#include "SubsonicEventCollection.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"


namespace UE::Subsonic::Editor::Test
{
	namespace ActionHeaderTestPrivate
	{
		// Most standard actions are private to SubsonicEngine, so they are found by path.
		const UScriptStruct* FindEngineAction(const TCHAR* StructName)
		{
			return FindObject<UScriptStruct>(nullptr, *FString::Printf(TEXT("/Script/SubsonicEngine.%s"), StructName));
		}

		// Constructed through reflection: the actions' virtuals are not exported, so a stack instance would not link.
		TInstancedStruct<Core::FSubsonicEventActionBase> MakeAction(const UScriptStruct& ActionStruct)
		{
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(&ActionStruct);
			return Action;
		}

		// Words as they read and arguments in braces, separated by bars.
		FString JoinSegments(const TArray<ActionHeader::FSegment>& Segments)
		{
			return FString::JoinBy(Segments, TEXT(" | "), [](const ActionHeader::FSegment& Segment)
			{
				return Segment.Argument.IsNone() ? Segment.Text.ToString() : FString::Printf(TEXT("{%s}"), *Segment.Argument.ToString());
			});
		}

		FString GetSegmentsString(const UScriptStruct& ActionStruct)
		{
			const TInstancedStruct<Core::FSubsonicEventActionBase> Action = MakeAction(ActionStruct);
			return JoinSegments(ActionHeader::GetSegments(ActionStruct, *Action.GetPtr()));
		}
	} // namespace ActionHeaderTestPrivate

	TEST_CLASS_WITH_FLAGS(ActionHeaderTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(ParseFormatSplitsWordsFromArguments)
		{
			using namespace ActionHeaderTestPrivate;

			const TArray<ActionHeader::FSegment> Segments = ActionHeader::ParseFormat(FText::FromString(TEXT("  {Type} of { Handle }  to {Modifier.Attenuation}{Extra} now ")));
			ASSERT_THAT(AreEqual(FString(TEXT("{Type} | of | {Handle} | to | {Modifier.Attenuation} | {Extra} | now")), JoinSegments(Segments)));
		}

		TEST_METHOD(ParseFormatDropsEmptyArgumentsAndReadsAnUnclosedBraceAsWords)
		{
			using namespace ActionHeaderTestPrivate;

			ASSERT_THAT(AreEqual(FString(TEXT("Play | then")), JoinSegments(ActionHeader::ParseFormat(FText::FromString(TEXT("Play {} then"))))));
			ASSERT_THAT(AreEqual(FString(TEXT("{Type} | with {Name")), JoinSegments(ActionHeader::ParseFormat(FText::FromString(TEXT("{Type} with {Name"))))));
			ASSERT_THAT(IsTrue(ActionHeader::ParseFormat(FText::GetEmpty()).IsEmpty()));
		}

		TEST_METHOD(AnActionWithoutAFormatReadsAsItsTypeAndName)
		{
			using namespace ActionHeaderTestPrivate;

			ASSERT_THAT(AreEqual(FString(TEXT("{Type} | {Handle}")), GetSegmentsString(*FSubsonicEventAction_GeneratorSourceStop::StaticStruct())));

			// The delay actions have no handle member.
			const UScriptStruct* DelayEvent = FindEngineAction(TEXT("SubsonicEventAction_DelayEvent"));
			ASSERT_THAT(IsNotNull(DelayEvent));
			ASSERT_THAT(AreEqual(FString(TEXT("{Type}")), GetSegmentsString(*DelayEvent)));
		}

		TEST_METHOD(StandardActionsReadAsSentences)
		{
			using namespace ActionHeaderTestPrivate;

			ASSERT_THAT(AreEqual(FString(TEXT("{Type} | on | {Handle}")), GetSegmentsString(*FSubsonicEventAction_GeneratorSourceSetParameters::StaticStruct())));

			const UScriptStruct* SetSound = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundSetSound"));
			ASSERT_THAT(IsNotNull(SetSound));
			ASSERT_THAT(AreEqual(FString(TEXT("{Type} | of | {Handle} | to | {Modifier.Sound}")), GetSegmentsString(*SetSound)));

			const UScriptStruct* PlaySound = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlaySound));
			ASSERT_THAT(AreEqual(FString(TEXT("{Type} | {Handle}")), GetSegmentsString(*PlaySound)));
		}

		TEST_METHOD(EveryActionHeaderArgumentShowsAWidget)
		{
			using namespace ActionHeaderTestPrivate;

			static const FName AbstractName = "Abstract";
			int32 NumActionTypes = 0;
			for (TObjectIterator<UScriptStruct> It; It; ++It)
			{
				const UScriptStruct* ActionStruct = *It;
				if (!ActionStruct->IsChildOf(Core::FSubsonicEventActionBase::StaticStruct()) || ActionStruct->HasMetaData(AbstractName))
				{
					continue;
				}

				++NumActionTypes;
				const TInstancedStruct<Core::FSubsonicEventActionBase> Action = MakeAction(*ActionStruct);
				for (const ActionHeader::FSegment& Segment : ActionHeader::GetSegments(*ActionStruct, *Action.GetPtr()))
				{
					if (Segment.Argument.IsNone() || Segment.Argument == ActionHeader::TypeArgument)
					{
						continue;
					}

					const ActionHeader::EArgumentKind Kind = ActionHeader::GetArgumentKind(*ActionStruct, Action.GetMemory(), Segment.Argument);
					ASSERT_THAT(IsTrue(Kind != ActionHeader::EArgumentKind::None, FString::Printf(TEXT("%s: {%s}"), *ActionStruct->GetName(), *Segment.Argument.ToString())));
				}
			}

			ASSERT_THAT(IsTrue(NumActionTypes > 0));
		}

		TEST_METHOD(SetsOfAssetsShowAnAssetPicker)
		{
			using namespace ActionHeaderTestPrivate;

			// Play Sound's Concurrency modifier holds a set of concurrency assets.
			const UScriptStruct* ConcurrencyModifier = FindEngineAction(TEXT("ActiveSoundPlayModifier_Concurrency"));
			ASSERT_THAT(IsNotNull(ConcurrencyModifier));
			FInstancedStruct Modifier;
			Modifier.InitializeAs(ConcurrencyModifier);
			ASSERT_THAT(IsTrue(ActionHeader::GetArgumentKind(*ConcurrencyModifier, Modifier.GetMemory(), "Concurrency") == ActionHeader::EArgumentKind::Asset));

			const UScriptStruct* PlaySound = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlaySound));
			const TInstancedStruct<Core::FSubsonicEventActionBase> Action = MakeAction(*PlaySound);
			ASSERT_THAT(IsTrue(ActionHeader::GetArgumentKind(*PlaySound, Action.GetMemory(), "Handle") == ActionHeader::EArgumentKind::Handle));
		}
	};
} // namespace UE::Subsonic::Editor::Test
