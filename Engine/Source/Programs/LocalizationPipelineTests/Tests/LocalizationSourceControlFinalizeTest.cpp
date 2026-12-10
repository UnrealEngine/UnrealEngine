// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationSourceControlFinalize.h"

#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	FPortableObjectFileState MakeState(const bool bExistsInDepot, const bool bIsOpenForAdd, const bool bIsOpenForEdit, const bool bIsOpenedByRun)
	{
		FPortableObjectFileState State;
		State.bExistsInDepot = bExistsInDepot;
		State.bIsOpenForAdd = bIsOpenForAdd;
		State.bIsOpenForEdit = bIsOpenForEdit;
		State.bIsOpenedByRun = bIsOpenedByRun;
		return State;
	}
}

TEST_CASE("System::Localization::Pipeline::SourceControlFinalize::DecideFinalizeAction", "[LocalizationPipeline]")
{
	SECTION("A file someone else opened for edit is left alone, whether or not the run changed it")
	{
		const FPortableObjectFileState OpenedByUser = MakeState(/*bExistsInDepot*/true, /*bIsOpenForAdd*/false, /*bIsOpenForEdit*/true, /*bIsOpenedByRun*/false);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Unchanged, OpenedByUser) == EPortableObjectFinalizeAction::LeaveAlone);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Modified, OpenedByUser) == EPortableObjectFinalizeAction::LeaveAlone);
	}

	SECTION("A file someone else opened for add is left alone, so it is not submitted with the run's change")
	{
		const FPortableObjectFileState AddedByUser = MakeState(/*bExistsInDepot*/true, /*bIsOpenForAdd*/true, /*bIsOpenForEdit*/false, /*bIsOpenedByRun*/false);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Added, AddedByUser) == EPortableObjectFinalizeAction::LeaveAlone);
	}

	SECTION("A file the run opened is kept when it changed, and reverted when only its header did")
	{
		const FPortableObjectFileState OpenedByRun = MakeState(/*bExistsInDepot*/true, /*bIsOpenForAdd*/false, /*bIsOpenForEdit*/true, /*bIsOpenedByRun*/true);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Modified, OpenedByRun) == EPortableObjectFinalizeAction::AlreadyOpen);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Unchanged, OpenedByRun) == EPortableObjectFinalizeAction::Revert);
	}

	SECTION("A file the run opened for add is kept even unchanged, as reverting would leave it out of the check-in")
	{
		const FPortableObjectFileState AddedByRun = MakeState(/*bExistsInDepot*/true, /*bIsOpenForAdd*/true, /*bIsOpenForEdit*/false, /*bIsOpenedByRun*/true);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Unchanged, AddedByRun) == EPortableObjectFinalizeAction::AlreadyOpen);
	}

	SECTION("A file nobody opened is added, edited, or left as the download wrote it")
	{
		CHECK(DecideFinalizeAction(EPortableObjectChange::Added, MakeState(false, false, false, false)) == EPortableObjectFinalizeAction::Add);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Modified, MakeState(true, false, false, false)) == EPortableObjectFinalizeAction::Edit);
		CHECK(DecideFinalizeAction(EPortableObjectChange::Unchanged, MakeState(true, false, false, false)) == EPortableObjectFinalizeAction::LeaveModified);
	}
}

}
