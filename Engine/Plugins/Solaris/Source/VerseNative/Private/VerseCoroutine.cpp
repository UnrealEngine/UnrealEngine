// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseCoroutine.h"
#include "VerseTask.h"

#if !WITH_VERSE_BPVM && WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
Verse::TGlobalHeapPtr<Verse::VWeakCellMap> GlobalValidVerseCallRegistry;
#endif
