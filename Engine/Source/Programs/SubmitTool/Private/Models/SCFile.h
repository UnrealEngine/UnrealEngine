// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "ISourceControlState.h"

using FSCFileRef = TSharedRef<ISourceControlState, ESPMode::ThreadSafe>;
