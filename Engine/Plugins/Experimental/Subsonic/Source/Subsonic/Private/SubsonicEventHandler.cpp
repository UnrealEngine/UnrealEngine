// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventHandler.h"

void FSubsonicEventDefinition::Execute() const
{
	for (const FSubsonicEventActionData& ActionData : Actions)
	{
		if (const FSubsonicEventActionBase* Action = ActionData.Action.GetPtr())
		{
			Action->Execute();
		}
	}
}