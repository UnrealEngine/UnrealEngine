// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Delegates/IDelegateInstance.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"

#include "SubsonicActiveSoundModifier_Reactive.generated.h"


// Forward Declarations


namespace UE::Subsonic
{
	// Executes event with the given name within the parent collection on completion. Hidden from the modifier menus for
	// now.
	USTRUCT(MinimalAPI, DisplayName = "Execute On Finished", meta = (Hidden))
	struct FSubsonicEventAction_ActiveSoundModifier_ExecuteOnFinished : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_ExecuteOnFinished() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		// Event in parent collection to execute.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FName Event;
	};
} // namespace UE::Subsonic
