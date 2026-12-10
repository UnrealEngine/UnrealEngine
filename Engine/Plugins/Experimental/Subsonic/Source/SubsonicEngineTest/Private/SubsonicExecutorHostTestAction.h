// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "SubsonicEventCollection.h"
#include "SubsonicSoundContainer.h"
#include "UObject/SoftObjectPtr.h"

#include "SubsonicExecutorHostTestAction.generated.h"

namespace UE::Subsonic::Test
{
	// Records the value it resolves for Value each time it executes, so a test can see which parameter
	// scope supplied it. Hidden keeps it out of the editor's Add Action menu.
	USTRUCT(meta = (Hidden))
	struct FSubsonicExecutorHostTestAction : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		UPROPERTY()
		float Value = 0.0f;

		static TArray<float>& GetResolvedValues();

	protected:
		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;
	};

	// Observes the bindings on Level and not those on Unobserved, and records each change of a bound value it hears of, with
	// Level as the context then resolves it, so a test can see which changes reach an action. Hidden keeps it out of the
	// editor's Add Action menu.
	USTRUCT(meta = (Hidden))
	struct FSubsonicObservingTestAction : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		UPROPERTY()
		float Level = 0.0f;

		UPROPERTY()
		float Unobserved = 0.0f;

		struct FNotification
		{
			Core::FActionHandle Action;
			TArray<FName> ParameterNames;
			TArray<FName> PropertyPaths;
			TArray<uint32> Keys;
			float Level = 0.0f;
		};

		// The key Level's binding takes, which each of its changes carries back.
		static constexpr uint32 LevelKey = 7;

		static TArray<FNotification>& GetNotifications();

		virtual bool ObservesBoundValue(FName PropertyPath, uint32& OutKey) const override;
		virtual void OnBoundValuesChanged(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext, TConstArrayView<Core::FObservedBindingChange> Changes) const override;

	protected:
		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override { }
	};

	// Holds a sound container and resolves it as an action does, so a test can see how the bindings nested in it overlay.
	// Hidden keeps it out of the editor's Add Action menu.
	USTRUCT(meta = (Hidden))
	struct FSubsonicResolveTestAction : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		UPROPERTY()
		FSoundContainer Sounds;

		FSoundContainer ResolveSounds(const Core::FExecutorContext& InContext) const
		{
			return ResolveParameter<FSoundContainer>(InContext, GET_MEMBER_NAME_CHECKED(FSubsonicResolveTestAction, Sounds));
		}
	};

	// Holds a top-level field of each type a test binds, and two fixed-size array fields no binding may drive, and
	// resolves one as an action does, so a test can see which parameters a top-level read takes. Hidden keeps it out of
	// the editor's Add Action menu.
	USTRUCT(meta = (Hidden))
	struct FSubsonicTopLevelReadTestAction : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		UPROPERTY()
		float Level = 0.0f;

		UPROPERTY()
		double Precise = 0.0;

		UPROPERTY()
		int32 Count = 0;

		UPROPERTY()
		TSoftObjectPtr<USoundWave> Wave;

		UPROPERTY()
		TObjectPtr<USoundWave> Waves[2];

		UPROPERTY()
		TSoftObjectPtr<USoundWave> SoftWaves[2];

		template <typename DataType>
		DataType Resolve(const Core::FExecutorContext& InContext, FName PropertyName) const
		{
			return ResolveParameter<DataType>(InContext, PropertyName);
		}
	};
} // namespace UE::Subsonic::Test
