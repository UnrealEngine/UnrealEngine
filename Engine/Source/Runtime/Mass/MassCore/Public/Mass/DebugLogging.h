// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Mass/ProcessingTypes.h"
#if WITH_MASSENTITY_DEBUG
#include "Mass/ExecutionContext.h"
#include "Mass/EntityHandle.h"
#include "Mass/Debugger.h"
#include "MassLogging.h"
#endif // WITH_MASSENTITY_DEBUG
#include "DebugLogging.generated.h"


struct FMassExecutionContext;
class UObject;

USTRUCT()
struct FMassDebugLogFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	TWeakObjectPtr<const UObject> LogOwner = nullptr;
};

namespace UE::Mass::Debug
{
	struct FLoggingContext
	{
#if WITH_MASSENTITY_DEBUG
		explicit FLoggingContext(const FMassExecutionContext& InContext, bool bInLogEverythingWhenRecording = true)
			: DebugFragmentsView(InContext.GetFragmentView<FMassDebugLogFragment>())
			, EntityListView(InContext.GetEntities())
			, bLogEverythingWhenRecording(bInLogEverythingWhenRecording)
		{
		}

		inline bool ShouldLogEntity(int32 EntityIndex, FColor* OutEntityColor = nullptr) const
		{
#if UE_MASS_RECORDING_ENABLED
			if (bLogEverythingWhenRecording
				&& DebugFragmentsView.IsValidIndex(EntityIndex)
				&& DebugFragmentsView[EntityIndex].LogOwner != nullptr
				&& UE::Mass::Logging::IsRecording())
			{
				return true;
			}
#endif // UE_MASS_RECORDING_ENABLED
			// If no actor owner or the visual logger is not recording, base it on the mass debugger
			return EntityListView.IsValidIndex(EntityIndex)
				&& IsDebuggingEntity(EntityListView[EntityIndex], OutEntityColor);
		}

		inline const UObject* GetLogOwner(int32 EntityIndex, const UObject* FallbackOwner = nullptr) const
		{
			return DebugFragmentsView.IsValidIndex(EntityIndex)
				? DebugFragmentsView[EntityIndex].LogOwner.Get()
				: FallbackOwner;
		}

	private:
		const TConstArrayView<FMassDebugLogFragment> DebugFragmentsView;
		const TConstArrayView<FMassEntityHandle> EntityListView;

		/** If true, ShouldLogEntity will return true when the visual logger is recording
		 *  If false, ShouldLogEntity will rely only on the MassDebugger
		 */
		const bool bLogEverythingWhenRecording = true;

#else

		explicit FLoggingContext(const FMassExecutionContext& Context, bool bInLogEverythingWhenRecording = true)
		{
		}

		bool ShouldLogEntity(int32 EntityIndex, FColor* OutEntityColor = nullptr) const
		{
			return false;
		}

		inline UObject* GetLogOwner(int32 EntityIndex, UObject* FallbackOwner = nullptr) const
		{
			return FallbackOwner;
		}
#endif // WITH_MASSENTITY_DEBUG
	};
} // namespace UE::Mass::Debug
