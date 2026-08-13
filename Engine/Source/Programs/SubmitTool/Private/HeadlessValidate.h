// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class FModelInterface;

// Runs the headless -validate (optionally -auto-submit) flow: drives validation with no Slate UI,
// streams machine-readable JSON Lines events (schema documented in HeadlessValidate.cpp), and
// returns the process exit code. Call only when -validate is on the command line.
int32 HeadlessValidateLoop(FModelInterface* ModelInterface);
