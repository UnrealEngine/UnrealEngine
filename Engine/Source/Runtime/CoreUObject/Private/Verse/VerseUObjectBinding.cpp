// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/VerseUObjectBinding.h"

#include "HAL/IConsoleManager.h"
#include "Misc/ConfigUtilities.h"

namespace UE::Private
{
	bool GIsVerseUObjectBindingActive = false;

	// Turning the switch on sets the other console variables the feature needs, so a prerequisite lives in code rather than
	// in an ini line that would fail silently.
	static void OnVerseUObjectBindingChanged(IConsoleVariable*)
	{
		if (!GIsVerseUObjectBindingActive)
		{
			return;
		}
		// Applied as an ini entry is: a variable registered later takes the value on registration.
		static const TCHAR* const NeededConsoleVariables[] =
		{
			// The linker's placeholder for a Verse class import the build has yet to generate.
			TEXT("IDO.Enable"),
		};
		for (const TCHAR* Name : NeededConsoleVariables)
		{
			UE::ConfigUtilities::OnSetCVarFromIniEntry(TEXT("verse.UObjectBinding"), Name, TEXT("1"), ECVF_SetByCode);
		}
	}

	static FAutoConsoleVariableRef CVarVerseUObjectBinding(
		TEXT("verse.UObjectBinding"),
		GIsVerseUObjectBindingActive,
		TEXT("Verse UObject binding: Verse deriving from and calling reflected UE and Blueprint types. Turning it on also sets the console variables the feature needs: IDO.Enable."),
		FConsoleVariableDelegate::CreateStatic(&OnVerseUObjectBindingChanged),
		ECVF_Default);
}
