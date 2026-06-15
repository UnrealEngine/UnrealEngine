// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class UObject;
namespace Verse { struct VPackage; }

COREUOBJECT_API void NotifyRegistrationEvent(UObject* Object);
void NotifyScriptVersePackage(Verse::VPackage* Package);
COREUOBJECT_API void NotifyRegistrationComplete();
