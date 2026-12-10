// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

#include "VersePredictsTypes.h"
#include "VersePredictsNetTypes.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVersePredicts, Log, All);

#define PREDICTS_LOG(Verbosity, Node, Format, ...)				\
	UE_LOGF(LogVersePredicts,									\
		    Verbosity,											\
		    "%ls\t%ls" Format,									\
		    *DebugStr(Node),									\
		    *FString::ChrN(GPredictsLogIndentSize, TEXT('\t')),	\
		    ##__VA_ARGS__)

#define PREDICTS_LOG_SCOPE(Verbosity, Node, Format, ...)	\
	PREDICTS_LOG(Verbosity, Node, Format, ##__VA_ARGS__);	\
	++GPredictsLogIndentSize;								\
	ON_SCOPE_EXIT { --GPredictsLogIndentSize; }

extern int GPredictsLogIndentSize;

FString DebugStr(const FVersePredictsID*);
FString DebugStr(FVersePredictsID);
FString DebugStr(const UObject*);
FString DebugStr(FVersePredictsNode);

#if WITH_VERSE_VM
FString DebugStr(const Verse::VObject*);
FString DebugStr(const Verse::VValue&);
#endif
