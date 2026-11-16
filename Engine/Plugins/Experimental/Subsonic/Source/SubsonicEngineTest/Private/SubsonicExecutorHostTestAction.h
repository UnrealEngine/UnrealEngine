// Copyright Epic Games, Inc. All Rights Reserved.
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
