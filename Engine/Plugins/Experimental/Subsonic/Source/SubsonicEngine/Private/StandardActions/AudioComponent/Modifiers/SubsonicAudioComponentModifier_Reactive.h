// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/IDelegateInstance.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"

#include "SubsonicAudioComponentModifier_Reactive.generated.h"


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	// Executes event with the given name within the parent collection on completion
	USTRUCT(MinimalAPI, DisplayName = "Execute On Finished")
	struct FSubsonicEventAction_AudioComponentModifier_ExecuteOnFinished : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_ExecuteOnFinished() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		// Event in parent collection to execute.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FName Event;

	private:
		// Should really be tracked by a data store to support cancelation, replacement, data-oriented execution ordering, const correctness, etc.
		mutable FDelegateHandle ActiveDelegate;
	};
} // namespace UE::Subsonic
