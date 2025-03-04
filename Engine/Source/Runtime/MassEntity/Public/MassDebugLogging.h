// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityElementTypes.h"
#include "MassProcessingTypes.h"
#if WITH_MASSENTITY_DEBUG
#include "MassExecutionContext.h"
#include "MassEntityHandle.h"
#include "MassDebugger.h"
#include "VisualLogger/VisualLogger.h"
#endif // WITH_MASSENTITY_DEBUG
#include "MassDebugLogging.generated.h"


struct FMassExecutionContext;
class UObject;

USTRUCT()
struct MASSENTITY_API FMassDebugLogFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	TWeakObjectPtr<UObject> LogOwner = nullptr;
};

namespace UE::Mass::Debug
{
	struct FLoggingContext
	{
#if WITH_MASSENTITY_DEBUG
		explicit FLoggingContext(const FMassExecutionContext& Context, bool bInCheckVisualLoggerForRecording = true)
			: DebugFragmentsView(Context.GetFragmentView<FMassDebugLogFragment>())
			, EntityListView(Context.GetEntities())
			, bCheckVisualLoggerForRecording(bInCheckVisualLoggerForRecording)
		{	
		}

		FORCEINLINE bool ShouldLogEntity(int32 EntityIndex, FColor* OutEntityColor = nullptr) const
		{
#if ENABLE_VISUAL_LOG
			if (DebugFragmentsView.IsValidIndex(EntityIndex)
				&& DebugFragmentsView[EntityIndex].LogOwner != nullptr 
				&& (bCheckVisualLoggerForRecording == false || FVisualLogger::IsRecording()))
			{
				return true;
			}
#endif // ENABLE_VISUAL_LOG
			// If no actor owner or the visual logger is not recording, base it on the mass debugger
			return EntityListView.IsValidIndex(EntityIndex)
				&& IsDebuggingEntity(EntityListView[EntityIndex], OutEntityColor);
		}

		FORCEINLINE UObject* GetLogOwner(int32 EntityIndex, UObject* FallbackOwner = nullptr) const
		{
			return DebugFragmentsView.IsValidIndex(EntityIndex)
				? DebugFragmentsView[EntityIndex].LogOwner.Get()
				: FallbackOwner;
		}

	private:
		const TConstArrayView<FMassDebugLogFragment> DebugFragmentsView;
		const TConstArrayView<FMassEntityHandle> EntityListView;
		const bool bCheckVisualLoggerForRecording = true;

#else

		explicit FLoggingContext(const FMassExecutionContext& Context, bool bInCheckVisualLoggerForRecording = true)
		{	
		}

		bool ShouldLogEntity(int32 EntityIndex, FColor* OutEntityColor = nullptr) const
		{
			return false;
		}

		FORCEINLINE UObject* GetLogOwner(int32 EntityIndex, UObject* FallbackOwner = nullptr) const
		{
			return FallbackOwner;
		}
#endif // WITH_MASSENTITY_DEBUG
	};
}