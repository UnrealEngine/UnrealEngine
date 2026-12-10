// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVerseSimulationModule.h"
#include "Modules/ModuleManager.h"
#include "VerseVM/VVMExecutionContext.h"

#include <limits>

#if WITH_ENGINE
	#include "Engine/EngineTypes.h"
	#include "Engine/World.h"
	#include "GameFramework/GameStateBase.h"
	#include "TimerManager.h"
	#include "UObject/WeakObjectPtr.h"
	#include "VerseContentScope.h"
#endif

#include "VerseSimulation.Simulation.gen.h"
#include "VerseSimulation.Simulation.gen.ipp"

//=================================================================================================
class FVerseSimulationModule : public IVerseSimulationModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

//-------------------------------------------------------------------------------------------------
void FVerseSimulationModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
}

//-------------------------------------------------------------------------------------------------
void FVerseSimulationModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.
}

//-------------------------------------------------------------------------------------------------
IVerseSimulationModule& IVerseSimulationModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseSimulationModule>(TEXT("VerseSimulation"));
}

IMPLEMENT_MODULE(FVerseSimulationModule, VerseSimulation)


namespace verse::Simulation
{
#if UE_VERSE_SIMULATION_OVERRIDES
		
	double (*GGetSimulationElapsedTimeOverride)() = nullptr;
	FVerseResult (*GSleepOverride)(TVerseCall<void> Call, double Seconds) = nullptr;

#endif // UE_VERSE_SIMULATION_OVERRIDES

	double GetDefaultSimulationElapsedTime()
	{
#if WITH_ENGINE
		// Todo: Should probably use the execution context used by the call rather than getting the active context

		if (!ensureMsgf(FContentScopeGuard::IsActive(), TEXT("The FContentScopeGuard is inactive.")))
		{
			return 0.0;
		}

		const UObject* WorldContext = FContentScopeGuard::GetActiveScope()->GetWorldContext();
		if (!ensureMsgf(WorldContext != nullptr, TEXT("The WorldContext is nullptr. This can happen if called outside of the shutdown of the game, which should not happen.")))
		{
			return 0.0;
		}

		const UWorld* World = WorldContext->GetWorld();
		if (ensureMsgf(World != nullptr, TEXT("World is invalid. Did the call execute after EndGame was triggered?")))
		{
			if (const AGameStateBase* GameState = World->GetGameState())
			{
				return GameState->GetServerWorldTimeSeconds();
			}
		}
#else
		ensureMsgf(false, TEXT("GetDefaultSimulationElapsedTime() is unimplemented when not built against the engine."));
#endif

		return 0.0;
	}


	FVerseResult DefaultSimulationSleep(TVerseCall<void> Call, double Seconds)
	{
#if WITH_ENGINE
		FExecutionContext ExecContext = FExecutionContext::GetActiveContext();

		if (!ensureMsgf(FContentScopeGuard::IsActive(), TEXT("The FContentScopeGuard is inactive.")))
		{
			return Call.Suspend(ExecContext);
		}

		const UObject* WorldContext = FContentScopeGuard::GetActiveScope()->GetWorldContext();
		if (!ensureMsgf(WorldContext != nullptr, TEXT("The WorldContext is nullptr. This can happen if the task is leaking outside of the shutdown of the game, which should not happen.")))
		{
			return Call.Suspend(ExecContext);
		}

		//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
		UWorld* World = WorldContext->GetWorld();
		if (ensureMsgf(World != nullptr, TEXT("World is invalid. Did the task execute after EndGame was triggered?")))
		{
			// Set up timer event and store handle
			// [May be replaced with Mind object for tracking and updating in the future]
			FTimerHandle SleepHandle;

			if (Seconds == 0.0)
			{
				//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
				// Wait until next tick/frame/update if `seconds` is zero
				SleepHandle = World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([StrongCall = TStrongVerseCall<void>(Call)]() mutable
					{
						FExecutionContext ExecContext = FExecutionContext::GetActiveContext();
						StrongCall.Return(ExecContext);
					}));
			}
			else
			{
				//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
				// Wait until specified amount of `seconds` have elapsed
				World->GetTimerManager().SetTimer(SleepHandle, FTimerDelegate::CreateLambda([StrongCall = TStrongVerseCall<void>(Call)]() mutable
					{
						FExecutionContext ExecContext = FExecutionContext::GetActiveContext();
						StrongCall.Return(ExecContext);
					}), Seconds, false);
			}

			Call.Defer(ExecContext, [SleepHandle, WorldRef = TWeakObjectPtr<UWorld>(World)]() mutable {
				UWorld* World = WorldRef.Get();

				if (ensureMsgf(World != nullptr, TEXT("World is not valid anymore. This can happen if the task is leaking outside of the shutdown of the game, which should not happen.")))
				{
					World->GetTimerManager().ClearTimer(SleepHandle);
				}
				});
		}

		return Call.Suspend(ExecContext);
#else
		ensureMsgf(false, TEXT("DefaultSimulationSleep() is unimplemented when not built against the engine."));
		return Call.Suspend(FExecutionContext::GetActiveContext());
#endif
	}


	double GetSimulationElapsedTime()
	{
#if UE_VERSE_SIMULATION_OVERRIDES
		if (GGetSimulationElapsedTimeOverride != nullptr)
		{
			return GGetSimulationElapsedTimeOverride();
		}
#endif

		return GetDefaultSimulationElapsedTime();
	}

	FVerseResult Sleep(TVerseCall<void> Call, double Seconds)
	{
		FExecutionContext ExecContext = FExecutionContext::GetActiveContext();

		//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
		// Return immediately if `seconds` is less than zero
		if (Seconds < 0.0)
		{
			return Call.Return(ExecContext);
		}

		//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
		// Wait forever if `seconds` is infinite and only calls back if aborted - such as via `race`
		if (Seconds == std::numeric_limits<double>::infinity())
		{
			return Call.Suspend(ExecContext);
		}

#if UE_VERSE_SIMULATION_OVERRIDES
		if (GSleepOverride != nullptr)
		{
			return GSleepOverride(Call, Seconds);
		}
#endif

		return DefaultSimulationSleep(Call, Seconds);
	}
} // namespace verse::Simulation
