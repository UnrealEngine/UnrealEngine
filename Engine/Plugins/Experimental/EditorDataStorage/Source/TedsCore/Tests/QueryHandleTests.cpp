// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "DataStorage/Handles.h"
#include "Misc/AutomationTest.h"

namespace UE::Editor::DataStorage::Tests
{
	BEGIN_DEFINE_SPEC(FTedsQueryHandleSpec, "Editor.DataStorage.Handles",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FTedsQueryHandleSpec)

	void FTedsQueryHandleSpec::Define()
	{
		Describe("QueryHandle default construction", [this]()
		{
			It("must equal InvalidQueryHandle so an unassigned member does not collide with a real slot-0 Gen-0 handle", [this]()
			{
				QueryHandle Default{};
				TestEqual(
					TEXT("QueryHandle{} must equal InvalidQueryHandle. This is to prevent an uninitialized QueryHandle from "
					"being used to unregistered a valid query."),
					Default,
					InvalidQueryHandle);
			});
		});
	}
} // namespace UE::Editor::DataStorage::Tests

#endif // WITH_TESTS
