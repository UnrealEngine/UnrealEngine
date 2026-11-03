// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UPCGEditorSubsystem;

namespace UE::PCGToolset::Private
{
	/** Returns the editor subsystem, raising a script error if it is unavailable. */
	UPCGEditorSubsystem* GetPCGEditorSubsystem();
}
