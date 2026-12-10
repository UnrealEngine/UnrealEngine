// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "WidgetBlueprintAnalysisExtensions.h"
#include "WidgetAnalysis/WidgetConnectionMapper.h"
#include "UMGEditorTestFlags.h"
#include "WidgetAnalysisTestUtils.h"
#include "WidgetBlueprintAnalysisTypes.h"

#include "Misc/AutomationTest.h"
#include "UObject/Object.h"

BEGIN_DEFINE_SPEC(
	FWidgetAnalysisExtensionsTest,
	"Editor.UMG.WidgetBlueprint.Analysis.AnalysisExtensions",
	UE::UMGEditor::Tests::Flags)

TArray<UE::WidgetAnalysis::FAnalysisExtensionHandle> Handles;

/** Registers an extension whose only hook appends Id to Visited, so the visit order can be read back. */
UE::WidgetAnalysis::FAnalysisExtensionHandle RegisterRecorder(int32 Id, TArray<int32>& Visited, bool bReadsClass);

/** Asks every extension to read a class, then returns the ids they recorded, comma-separated. */
FString Visit(TArray<int32>& Visited);

END_DEFINE_SPEC(FWidgetAnalysisExtensionsTest)

UE::WidgetAnalysis::FAnalysisExtensionHandle FWidgetAnalysisExtensionsTest::RegisterRecorder(
	const int32 Id, TArray<int32>& Visited, const bool bReadsClass)
{
	UE::WidgetAnalysis::FAnalysisExtension Extension;
	Extension.MapSourceClassConnections = [Id, &Visited, bReadsClass](const UClass&, TArray<FViewModelWidgetConnections>&)
	{
		Visited.Add(Id);
		return bReadsClass;
	};
	const UE::WidgetAnalysis::FAnalysisExtensionHandle Handle = UE::WidgetAnalysis::RegisterAnalysisExtension(MoveTemp(Extension));
	Handles.Add(Handle);
	return Handle;
}

FString FWidgetAnalysisExtensionsTest::Visit(TArray<int32>& Visited)
{
	Visited.Reset();
	TArray<FViewModelWidgetConnections> Widgets;
	(void)FWidgetConnectionMapper::MapSourceClassConnections(*UObject::StaticClass(), Widgets);
	return FString::JoinBy(Visited, TEXT(","), [](const int32 Id) { return FString::FromInt(Id); });
}

void FWidgetAnalysisExtensionsTest::Define()
{
	AfterEach([this]()
	{
		for (const UE::WidgetAnalysis::FAnalysisExtensionHandle& Handle : Handles)
		{
			UE::WidgetAnalysis::UnregisterAnalysisExtension(Handle);
		}
		Handles.Reset();
	});

	Describe("RegisterAnalysisExtension", [this]()
	{
		It("visits extensions in registration order", [this]()
		{
			TArray<int32> Visited;
			RegisterRecorder(1, Visited, false);
			RegisterRecorder(2, Visited, false);
			RegisterRecorder(3, Visited, false);

			TestEqual(TEXT("visit order"), Visit(Visited), FString(TEXT("1,2,3")));
		});

		It("gives each registration its own valid handle", [this]()
		{
			TArray<int32> Visited;
			const UE::WidgetAnalysis::FAnalysisExtensionHandle First = RegisterRecorder(1, Visited, false);
			const UE::WidgetAnalysis::FAnalysisExtensionHandle Second = RegisterRecorder(2, Visited, false);

			TestTrue(TEXT("first handle is valid"), First.IsValid());
			TestTrue(TEXT("second handle is valid"), Second.IsValid());
			TestNotEqual(TEXT("handles differ"), First.Id, Second.Id);
		});

		It("accepts an extension with no hooks set", [this]()
		{
			Handles.Add(UE::WidgetAnalysis::RegisterAnalysisExtension(UE::WidgetAnalysis::FAnalysisExtension()));

			TArray<int32> Visited;
			RegisterRecorder(1, Visited, false);

			TestEqual(TEXT("the hookless extension does not stop the others"), Visit(Visited), FString(TEXT("1")));
		});
	});

	Describe("UnregisterAnalysisExtension", [this]()
	{
		It("removes only the given extension", [this]()
		{
			TArray<int32> Visited;
			RegisterRecorder(1, Visited, false);
			const UE::WidgetAnalysis::FAnalysisExtensionHandle Middle = RegisterRecorder(2, Visited, false);
			RegisterRecorder(3, Visited, false);

			UE::WidgetAnalysis::UnregisterAnalysisExtension(Middle);

			TestEqual(TEXT("visit order"), Visit(Visited), FString(TEXT("1,3")));
		});

		It("ignores an unset or already-removed handle", [this]()
		{
			TArray<int32> Visited;
			const UE::WidgetAnalysis::FAnalysisExtensionHandle Handle = RegisterRecorder(1, Visited, false);

			UE::WidgetAnalysis::UnregisterAnalysisExtension(UE::WidgetAnalysis::FAnalysisExtensionHandle());
			UE::WidgetAnalysis::UnregisterAnalysisExtension(Handle);
			UE::WidgetAnalysis::UnregisterAnalysisExtension(Handle);

			TestEqual(TEXT("nothing is visited"), Visit(Visited), FString());
		});
	});

	Describe("FWidgetConnectionMapper::MapSourceClassConnections", [this]()
	{
		It("returns true once any extension reads the class, and keeps asking the rest", [this]()
		{
			TArray<int32> Visited;
			RegisterRecorder(1, Visited, true);
			RegisterRecorder(2, Visited, false);

			TArray<FViewModelWidgetConnections> Widgets;
			TestTrue(TEXT("an extension read the class"), FWidgetConnectionMapper::MapSourceClassConnections(*UObject::StaticClass(), Widgets));
			TestEqual(TEXT("both extensions were asked"), FString::JoinBy(Visited, TEXT(","), [](const int32 Id) { return FString::FromInt(Id); }), FString(TEXT("1,2")));
		});

		It("returns false when no extension reads the class", [this]()
		{
			TArray<int32> Visited;
			RegisterRecorder(1, Visited, false);

			TArray<FViewModelWidgetConnections> Widgets;
			TestFalse(TEXT("no extension read the class"), FWidgetConnectionMapper::MapSourceClassConnections(*UObject::StaticClass(), Widgets));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
