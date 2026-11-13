// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VersePredictsNetTypes.h"

void PredictsSerializeTopLevelSave(VersePredictsNet::FReplicationContext&);
void PredictsSerializeTopLevelLoad(VersePredictsNet::FReplicationContext&);

/** Writes the current value of one <predicts> field of ObjectCellID and records the managed objects it references as relevancy dependents of that field. */
void PredictsSaveFieldValue(FVersePredictsID ObjectCellID, const FAnsiString& VarKey, VersePredictsNet::FReplicationContext&);

/** Reads one <predicts> field value into the field staged by RepContext.GetObjectField; sets RepContext.bClientUnresolvedRef when it references an object the client can't resolve yet. */
void PredictsLoadFieldValue(FVersePredictsID ObjectCellID, const FAnsiString& VarKey, VersePredictsNet::FReplicationContext&);

void PredictsSerializeChunkHeader(VersePredictsNet::FChunkHeader&, FArchive&);

bool PredictsSerializeClientErrorReport(VersePredictsNet::FClientErrorReport&, FArchive&);
