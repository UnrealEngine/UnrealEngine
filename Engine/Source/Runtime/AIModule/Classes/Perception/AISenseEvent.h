// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "EngineDefines.h"
#include "Perception/AIPerceptionTypes.h"
#include "AISenseEvent.generated.h"

UCLASS(ClassGroup = AI, abstract, EditInlineNew, config = Game, MinimalAPI)
class UAISenseEvent : public UObject
{
	GENERATED_BODY()

public:
	virtual FAISenseID GetSenseID() const PURE_VIRTUAL(UAISenseEvent::GetSenseID, return FAISenseID::InvalidID(););

	/**
	 * Checked by UAIPerceptionSystem::ReportEvent before the event's sense is looked up, so the result doesn't depend on any listener existing.
	 * @param OutError	Why the event can't be reported, set when returning false.
	 * @return Whether the event is complete enough to be reported.
	 */
	virtual bool CanBeReported(FString& OutError) const
	{
		return true;
	}

#if ENABLE_VISUAL_LOG
	virtual void DrawToVLog(UObject& LogOwner) const {}
#else
	void DrawToVLog(UObject& LogOwner) const {}
#endif // ENABLE_VISUAL_LOG
};
