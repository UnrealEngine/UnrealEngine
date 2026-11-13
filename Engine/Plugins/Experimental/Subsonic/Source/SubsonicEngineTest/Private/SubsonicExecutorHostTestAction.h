// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "SubsonicEventCollection.h"
#include "SubsonicSoundContainer.h"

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
} // namespace UE::Subsonic::Test
