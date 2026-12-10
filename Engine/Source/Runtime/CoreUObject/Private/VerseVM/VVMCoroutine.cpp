// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/VVMCoroutine.h"

#if !WITH_VERSE_BPVM && WITH_VERSE_CALL_USE_AFTER_FREE_CHECK
Verse::TGlobalHeapPtr<Verse::VWeakCellMap> GlobalValidVerseCallRegistry;
#endif
