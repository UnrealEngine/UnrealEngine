// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantProjectIdConsoleVar.h"

#include "HAL/IConsoleManager.h"

namespace UE::AIAssistant
{
	IConsoleVariable* FindProjectIdConsoleVariable()
	{
		return IConsoleManager::Get().FindConsoleVariable(*ProjectIdConsoleVariableName);
	}

	ScopedProjectIdConsoleVariableRestorer::ScopedProjectIdConsoleVariableRestorer()
	{
		IConsoleVariable* ProjectIdConsoleVariable = FindProjectIdConsoleVariable();
		if (ProjectIdConsoleVariable)
		{
			PreviousValue.Emplace(ProjectIdConsoleVariable->GetString());
		}
	}

	ScopedProjectIdConsoleVariableRestorer::~ScopedProjectIdConsoleVariableRestorer()
	{
		if (PreviousValue.IsSet())
		{
			FindProjectIdConsoleVariable()->Set(*PreviousValue.GetValue());
		}
	}
}
