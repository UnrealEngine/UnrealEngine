// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VersePredictsNetTypes.h"

void PredictsSerializeTopLevelSave(VersePredictsNet::FReplicationContext&);

/** Read tombstones and definitions into the pending update. Stop before state cells, or pause on an unloaded class and return false. Headers that are not ready stay pending. */
bool PredictsSerializeTopLevelLoadDefinitions(VersePredictsNet::FReplicationContext&);

/** Read state cells once the definitions are live. */
void PredictsSerializeTopLevelLoadState(VersePredictsNet::FReplicationContext&);

/** Writes the current value of one <predicts> field of ObjectCellID and records the managed objects it references as relevancy dependents of that field. */
void PredictsSaveFieldValue(FVersePredictsID ObjectCellID, const FAnsiString& VarKey, VersePredictsNet::FReplicationContext&);

/** Reads one <predicts> field value into the value RepContext.GetObjectField supplies for it; sets RepContext.bClientUnresolvedRef when it references an object the client can't resolve yet. */
void PredictsLoadFieldValue(FVersePredictsID ObjectCellID, const FAnsiString& VarKey, VersePredictsNet::FReplicationContext&);

void PredictsSerializeChunkHeader(VersePredictsNet::FChunkHeader&, FArchive&);

bool PredictsSerializeClientErrorReport(VersePredictsNet::FClientErrorReport&, FArchive&);
