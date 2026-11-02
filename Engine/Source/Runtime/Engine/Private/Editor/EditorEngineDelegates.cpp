// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/EditorEngineDelegates.h"

#if WITH_EDITOR

// UE59 AIX-13 (from //UE5/Release-5.8-MTF CL 58841716; only the delegates 5.9 broadcasts)
namespace UE::Editor::PIE
{
	FOnPIEEvent OnPostStarted;
	FSimpleMulticastDelegate OnCancel;
}

#endif // WITH_EDITOR
