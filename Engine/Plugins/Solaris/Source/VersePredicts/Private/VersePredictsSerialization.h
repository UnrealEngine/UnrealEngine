// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VersePredictsNetTypes.h"

void PredictsSerializeTopLevelSave(VersePredictsNet::FReplicationContext&);
void PredictsSerializeTopLevelLoad(VersePredictsNet::FReplicationContext&);

void PredictsSerializeChunkHeader(VersePredictsNet::FChunkHeader&, FArchive&);

bool PredictsSerializeClientErrorReport(VersePredictsNet::FClientErrorReport&, FArchive&);
