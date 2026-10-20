// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// Runs the headless -jira-login flow: the Jira OAuth browser login, saving the token for SubmitTool runs
// started afterwards.
// Emits the JSON Lines events documented in HeadlessJiraLogin.cpp and force-exits with the code.
// Call only when -jira-login is on the command line.
int32 HeadlessJiraLoginLoop();
