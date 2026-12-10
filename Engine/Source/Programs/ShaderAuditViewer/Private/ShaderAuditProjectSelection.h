// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::ShaderAudit
{
	FString SelectStartupProject(const TArray<FString>& Arguments, const TArray<FString>& Candidates, const FString& RememberedProject);
	TArray<FString> BuildProjectArguments(const TArray<FString>& Arguments, const FString& Project, bool bSwitchProject = false);
	TArray<FString> DiscoverStartupProjects();
	FString ReadRememberedProject();
	void RememberProject(const FString& Project);
	/** Shows the project picker and starts a new viewer process with the selected project. Returns true if that process started; the caller then exits. */
	bool PickProjectAndRelaunch(const TArray<FString>& Candidates, const TArray<FString>& Arguments, bool bSwitchProject = false);
}
