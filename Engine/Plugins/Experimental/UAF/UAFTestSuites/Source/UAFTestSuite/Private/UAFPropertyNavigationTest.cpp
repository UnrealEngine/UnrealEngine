// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Logging/TokenizedMessage.h"
#include "StructUtils/InstancedStruct.h"
#include "UAFNavigationToken.h"
#include "UAFVariableNavigationRequest.h"
#include "UObject/Package.h"
#include "WorkspaceNavigation.h"

// UAF side of property navigation: FUAFNavigationToken carries the target and the workspace request unchanged to the
// compiler-results click handler. The base FWorkspaceNavigationRequest path building is covered in the Workspace plugin
// (Editor.Workspace.Navigation, WorkspaceNavigationTests.cpp).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUAFPropertyNavigationRequestTest, "Animation.UAF.Navigation.PropertyNavigationRequest", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUAFPropertyNavigationRequestTest::RunTest(const FString& InParameters)
{
	UObject* Target = GetTransientPackage();

	// The compiler-message token carries the target and the property request through to the click handler
	{
		const TInstancedStruct<FWorkspaceNavigationRequest> Request = FWorkspaceNavigationRequest::MakeForDetails(Target, TEXT("LayerWeight.Value"));
		const TSharedRef<FUAFNavigationToken> Token = FUAFNavigationToken::Create(Target, Request, FText::FromString(TEXT("LayerWeight.Value")));

		TestTrue(TEXT("Token type is the one the compiler-results handler reads"), Token->GetType() == EMessageToken::AssetName);
		TestTrue(TEXT("Token target"), Token->GetTarget() == Target);
		TestEqual(TEXT("Token label"), Token->ToText().ToString(), FString(TEXT("LayerWeight.Value")));

		const FWorkspaceNavigationRequest* TokenRequest = Token->GetRequest().GetPtr<FWorkspaceNavigationRequest>();
		if (TestNotNull(TEXT("Token request"), TokenRequest))
		{
			const TConstArrayView<FPropertyBindingPathSegment> Segments = TokenRequest->DetailsPropertyPath.GetSegments();
			if (TestEqual(TEXT("Token request keeps the details path"), Segments.Num(), 2))
			{
				TestEqual(TEXT("Token request segment 0"), Segments[0].GetName(), FName(TEXT("LayerWeight")));
				TestEqual(TEXT("Token request segment 1"), Segments[1].GetName(), FName(TEXT("Value")));
			}
		}
	}

	// A derived (outliner-targeted) UAF request is still readable as the base type and focuses no details row by default
	{
		FUAFVariableNavigationRequest VariableRequest;
		VariableRequest.VariableName = TEXT("MyVariable");
		const TInstancedStruct<FUAFVariableNavigationRequest> Request = TInstancedStruct<FUAFVariableNavigationRequest>::Make(VariableRequest);
		const TSharedRef<FUAFNavigationToken> Token = FUAFNavigationToken::Create(Target, Request, FText::FromName(VariableRequest.VariableName));

		const FWorkspaceNavigationRequest* BaseRequest = Token->GetRequest().GetPtr<FWorkspaceNavigationRequest>();
		if (TestNotNull(TEXT("Derived request as base"), BaseRequest))
		{
			TestTrue(TEXT("Derived request focuses no details row"), BaseRequest->DetailsPropertyPath.IsPathEmpty());
		}
		TestNotNull(TEXT("Derived request keeps its type"), Token->GetRequest().GetPtr<FUAFVariableNavigationRequest>());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
