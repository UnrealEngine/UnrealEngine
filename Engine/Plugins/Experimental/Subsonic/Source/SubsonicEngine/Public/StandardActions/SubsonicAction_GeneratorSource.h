// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Sound/SoundWave.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicParameterStore.h"

#include "SubsonicAction_GeneratorSource.generated.h"

namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, meta = (Hidden), DisplayName = "Play Sound (GeneratorSource)")
		struct FSubsonicEventAction_GeneratorSourcePlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourcePlay() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual void IsDataValid(const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;

		virtual void OnPostLoad() override;
#endif // WITH_EDITOR

	public:
		// Addressable name of Generator source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of source accessor.  If set to executor, named source is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named source
		// in the global pool.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		// Sound + opt-in parameter store. Defaults are seeded via the parameter
		// selector menu (Default group is always available; Graph Inputs and
		// interface groups appear when the Sound exposes them).
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FGeneratorSourceContext Context;
	};

	USTRUCT(MinimalAPI, meta = (Hidden), DisplayName = "Set Parameters (GeneratorSource)")
	struct FSubsonicEventAction_GeneratorSourceSetParameters : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceSetParameters() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual void IsDataValid(const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR

	public:
		// Addressable name of Generator source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of source accessor.  If set to executor, named source is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named source
		// in the global pool.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		// Parameters to apply. No Sound is authored here; the parameters resolve against
		// whichever sound is live on the addressed source.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;
	};

	USTRUCT(MinimalAPI, meta = (Hidden), DisplayName = "Stop Sound (GeneratorSource)")
	struct FSubsonicEventAction_GeneratorSourceStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceStop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
#endif // WITH_EDITOR

	public:
		// Addressable name of source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of source accessor.  If set to executor, named source is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named source
		// in the global pool.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;
	};
} // namespace UE::Subsonic
