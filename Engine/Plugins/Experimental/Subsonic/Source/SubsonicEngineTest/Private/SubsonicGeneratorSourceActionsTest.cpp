// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "MetasoundSource.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicEventCollection.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicValidation.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"

namespace UE::Subsonic::Test
{
	namespace GeneratorSourceActionsTestPrivate
	{
		using FActionStruct = TInstancedStruct<Core::FSubsonicEventActionBase>;

#if WITH_EDITOR
		// Keys rather than messages, so the checks survive rewording.
		TArray<FString> ValidateAction(const FActionStruct& Action)
		{
			Core::FSubsonicEvent OwningEvent;
			TArray<Core::Validation::FSubsonicDataValidationContext> Findings;
			Action.Get().IsDataValid(OwningEvent, 0, Findings);

			TArray<FString> Keys;
			for (const Core::Validation::FSubsonicDataValidationContext& Finding : Findings)
			{
				Keys.Add(FTextInspector::GetKey(Finding.Message).Get(FString()));
			}
			return Keys;
		}
#endif // WITH_EDITOR

		FActionStruct MakePlayAction(USoundWave* Sound)
		{
			FActionStruct Action = FActionStruct::Make<FSubsonicEventAction_GeneratorSourcePlay>();
			Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sound = Sound;
			return Action;
		}
	} // namespace GeneratorSourceActionsTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicGeneratorSourceActionsTest, "Audio.Subsonic.Engine.GeneratorSourceActions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(BaseParametersFillOneFloatPerBuiltInParameter)
		{
			FGeneratorSourceBaseParameters Parameters;
			Parameters.Volume = -6.0f;
			Parameters.PitchShift = 7.0f;
			Parameters.LowpassCutoff = 8000.0f;
			Parameters.HighpassCutoff = 120.0f;
			Parameters.StartTime = 0.125f;
			Parameters.StopTime = 2.5f;
			Parameters.AttackTime = 0.25f;
			Parameters.DecayTime = 0.75f;
			Parameters.ReleaseTime = 1.5f;

			// Distinct values, so a field written under another's name fails.
			const TPair<FName, float> Expected[] =
			{
				{ BuiltInParameters::Volume, -6.0f },
				{ BuiltInParameters::PitchShift, 7.0f },
				{ BuiltInParameters::LowpassCutoff, 8000.0f },
				{ BuiltInParameters::HighpassCutoff, 120.0f },
				{ BuiltInParameters::StartTime, 0.125f },
				{ BuiltInParameters::StopTime, 2.5f },
				{ BuiltInParameters::AttackTime, 0.25f },
				{ BuiltInParameters::DecayTime, 0.75f },
				{ BuiltInParameters::ReleaseTime, 1.5f }
			};

			const FGeneratorSourceParameterStore Store = Parameters.MakeParameterStore();
			ASSERT_THAT(AreEqual(static_cast<int32>(UE_ARRAY_COUNT(Expected)), Store.Parameters.GetNumPropertiesInBag()));

			for (const TPair<FName, float>& Entry : Expected)
			{
				const FPropertyBagPropertyDesc* Desc = Store.Parameters.FindPropertyDescByName(Entry.Key);
				ASSERT_THAT(IsNotNull(Desc));
				ASSERT_THAT(IsTrue(Desc->ValueType == EPropertyBagPropertyType::Float));

				const TValueOrError<float, EPropertyBagResult> Value = Store.Parameters.GetValueFloat(Entry.Key);
				ASSERT_THAT(IsTrue(Value.HasValue()));
				ASSERT_THAT(IsNear(Entry.Value, Value.GetValue(), UE_KINDA_SMALL_NUMBER));
			}
		}

		// Validation and Inspector visibility are editor-only hooks.
#if WITH_EDITOR
		TEST_METHOD(PlaySourceWarnsUnlessItsSoundIsAWaveOrAMetaSound)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_NoSound") }, ValidateAction(MakePlayAction(nullptr))));
			ASSERT_THAT(AreEqual(0, ValidateAction(MakePlayAction(NewObject<USoundWave>(GetTransientPackage()))).Num()));
			ASSERT_THAT(AreEqual(0, ValidateAction(MakePlayAction(NewObject<UMetaSoundSource>(GetTransientPackage()))).Num()));

			USoundWaveProcedural* ProceduralWave = NewObject<USoundWaveProcedural>(GetTransientPackage());
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_InvalidClass") }, ValidateAction(MakePlayAction(ProceduralWave))));
		}

		TEST_METHOD(PlaySourceShowsTheBaseParametersOnlyForAPlainWave)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			const FName ParametersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Parameters);
			ASSERT_THAT(IsTrue(MakePlayAction(nullptr).Get().IsPropertyVisible(ParametersName)));
			ASSERT_THAT(IsTrue(MakePlayAction(NewObject<USoundWave>(GetTransientPackage())).Get().IsPropertyVisible(ParametersName)));

			// A MetaSound plays with Context's store instead, and the Sound itself stays in view.
			const FActionStruct PlayMetaSound = MakePlayAction(NewObject<UMetaSoundSource>(GetTransientPackage()));
			ASSERT_THAT(IsFalse(PlayMetaSound.Get().IsPropertyVisible(ParametersName)));
			ASSERT_THAT(IsTrue(PlayMetaSound.Get().IsPropertyVisible(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context))));
		}
#endif // WITH_EDITOR
	};
} // namespace UE::Subsonic::Test
