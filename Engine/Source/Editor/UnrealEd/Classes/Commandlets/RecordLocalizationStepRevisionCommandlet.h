// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "RecordLocalizationStepRevisionCommandlet.generated.h"

/**
 * Records the revision localization steps succeeded at in their localization info files, for the steps that run
 * outside the localization commandlets, such as a download from or an upload to a localization provider.
 *
 * It touches nothing but those files, so it needs no project and no plugin other than revision control's, which lets it
 * start in seconds:
 *   UnrealEditor-Cmd -run=RecordLocalizationStepRevision -NoEnginePlugins -EnablePlugins=PerforceSourceControl
 *     -RecordList=<file> [-Revision=<revision>] [-EnableSCC <revision control settings>]
 *
 * Each line of the record list is a step name, the revisions to record as a comma-separated list of LastSucceeded and LastChanged, and
 * the path of a localization info file, separated by tabs. "Clear" in place of the revisions forgets every revision recorded for the
 * step, and is the only kind of record that needs no -Revision.
 *
 * With revision control, the files are checked out or marked for add and never submitted: that is left to whoever submits the rest of
 * the localization changes, so that nothing else pending goes in with them.
 */
UCLASS()
class URecordLocalizationStepRevisionCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
