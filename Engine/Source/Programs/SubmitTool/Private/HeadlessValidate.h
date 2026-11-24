// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class FModelInterface;

// Process exit codes for the headless modes; what each code means is per-mode.
enum class EValidateExitCode : int32
{
	Passed         = 0,
	OptionalFailed = 1,
	RequiredFailed = 2,
	SessionError   = 3,
	Timeout        = 4,
	SubmitFailed   = 5,
	NotSubmitted   = 6,
	UpdateStaged   = 7,
	// Lore only: the change was committed and pushed, but the change request could not be created.
	ReviewFailed   = 8,
};

// Runs the headless -validate (optionally -auto-submit) flow: drives validation with no Slate UI,
// streams machine-readable JSON Lines events (schema documented in HeadlessValidate.cpp), and
// returns the process exit code. Call only when -validate is on the command line.
int32 HeadlessValidateLoop(FModelInterface* ModelInterface);
