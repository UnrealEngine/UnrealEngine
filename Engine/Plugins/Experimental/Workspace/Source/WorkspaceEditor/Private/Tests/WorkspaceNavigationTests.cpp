// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "WorkspaceNavigation.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"

// Covers FWorkspaceNavigationRequest::MakeForDetails, which builds the details path that
// FWorkspaceEditor::ResolvePendingDetailsNavigation suffix-matches against the details rows.
TEST_CLASS(FWorkspaceNavigationRequestTests, "Editor.Workspace.Navigation")
{
	UObject* Target = GetTransientPackage();

	TEST_METHOD(NestedPropertyChainBuildsOneSegmentPerProperty)
	{
		const TInstancedStruct<FWorkspaceNavigationRequest> Request = FWorkspaceNavigationRequest::MakeForDetails(Target, TEXT("AnimNode.BaseNode.StartTime"));
		ASSERT_THAT(IsTrue(Request.IsValid()));

		const FWorkspaceNavigationRequest& Base = Request.Get<FWorkspaceNavigationRequest>();
		ASSERT_THAT(IsTrue(Base.NavigationObject.Get() == Target));

		const TConstArrayView<FPropertyBindingPathSegment> Segments = Base.DetailsPropertyPath.GetSegments();
		ASSERT_THAT(AreEqual(3, Segments.Num()));
		ASSERT_THAT(AreEqual(FName(TEXT("AnimNode")), Segments[0].GetName()));
		ASSERT_THAT(AreEqual(FName(TEXT("BaseNode")), Segments[1].GetName()));
		ASSERT_THAT(AreEqual(FName(TEXT("StartTime")), Segments[2].GetName()));
		// No array index means any element
		ASSERT_THAT(AreEqual(static_cast<int32>(INDEX_NONE), Segments[0].GetArrayIndex()));
	}

	TEST_METHOD(ArrayElementRestrictsMatchToThatElement)
	{
		const TInstancedStruct<FWorkspaceNavigationRequest> Request = FWorkspaceNavigationRequest::MakeForDetails(Target, TEXT("SampleData[3].SampleValue"));
		const TConstArrayView<FPropertyBindingPathSegment> Segments = Request.Get<FWorkspaceNavigationRequest>().DetailsPropertyPath.GetSegments();

		ASSERT_THAT(AreEqual(2, Segments.Num()));
		ASSERT_THAT(AreEqual(FName(TEXT("SampleData")), Segments[0].GetName()));
		ASSERT_THAT(AreEqual(3, Segments[0].GetArrayIndex()));
		ASSERT_THAT(AreEqual(FName(TEXT("SampleValue")), Segments[1].GetName()));
	}

	TEST_METHOD(EmptyPathKeepsTargetAndFocusesNoRow)
	{
		const TInstancedStruct<FWorkspaceNavigationRequest> Request = FWorkspaceNavigationRequest::MakeForDetails(Target, FString());
		const FWorkspaceNavigationRequest& Base = Request.Get<FWorkspaceNavigationRequest>();

		ASSERT_THAT(IsTrue(Base.DetailsPropertyPath.IsPathEmpty()));
		ASSERT_THAT(IsTrue(Base.NavigationObject.Get() == Target));
	}

	TEST_METHOD(DefaultRequestFocusesNoRow)
	{
		const FWorkspaceNavigationRequest Request;
		ASSERT_THAT(IsTrue(Request.DetailsPropertyPath.IsPathEmpty()));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
