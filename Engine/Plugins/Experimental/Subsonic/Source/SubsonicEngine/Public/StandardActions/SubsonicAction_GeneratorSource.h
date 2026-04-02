// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Sound/SoundWave.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicParameterStore.h"

#include "SubsonicAction_GeneratorSource.generated.h"

namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Play Sound (GeneratorSource)")
		struct FSubsonicEventAction_GeneratorSourcePlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourcePlay() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle) const override;

	public:
		// Addressable name of Generator source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FName Name = "Sound01";

		// Sound to play.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundWave> Sound;

		// Scope of source accessor.  If set to event, provided name is used
		// to address the same source within the event, collection the same source
		// within the collection, etc.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Collection;

		// Authored parameters applied to the generator at play time (lowest priority layer).
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FSubsonicParameterStore Parameters;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Stop Sound (GeneratorSource)")
	struct FSubsonicEventAction_GeneratorSourceStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceStop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle) const override;

	public:
		// Addressable name of source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FName Name = "Sound01";

		// Scope of source accessor.  If set to event, provided name is used
		// to address the same source within the event, collection the same source
		// within the collection, etc.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Collection;
	};
} // namespace UE::Subsonic