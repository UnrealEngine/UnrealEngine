// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/EngineVersionComparison.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_VERSION_NEWER_THAN_OR_EQUAL(6,0,0)

#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "GameplayCameras.h"
#include "GameplayCamerasEditorSubsystem.h"
#include "Misc/AutomationTest.h"

#include <limits>

#if UE_GAMEPLAY_CAMERAS_TRACE
#include "Debug/CameraDebugBlockStorage.h"
#include "Debug/CameraDebugClock.h"
#include "Debug/CameraDebugRenderer.h"
#include "Debug/CameraSystemTrace.h"
#include "Debug/CategoryTitleDebugBlock.h"
#include "GameplayCamerasEditorRecordingHelpers.h"
#include "IRewindDebugger.h"
#include "Misc/StringBuilder.h"
#include "Model/PointTimeline.h"
#include "Serialization/MemoryWriter.h"
#include "Trace/CameraSystemTraceProvider.h"
#include "TraceServices/Containers/SlabAllocator.h"
#endif

namespace UE::Cameras::Tests::RecordingScripting
{
	FString CaptureScriptErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

#if UE_GAMEPLAY_CAMERAS_TRACE
	FCategoryTitleDebugBlock* AddTitle(FCameraDebugBlockStorage& Storage, FCameraDebugBlock& Parent, const TCHAR* Category, const TCHAR* Title)
	{
		FCategoryTitleDebugBlock* Block = Storage.BuildDebugBlock<FCategoryTitleDebugBlock>(Category, Title);
		Parent.AddChild(Block);
		return Block;
	}

	void AddEvaluation(TraceServices::TPointTimeline<FCameraSystemTraceFrameData>& Timeline, double TraceTime, double RecordingTime, int32 CameraSystemId, float FieldOfView)
	{
		FCameraSystemTraceFrameData FrameData;
		FrameData.RecordingTime = RecordingTime;
		FrameData.CameraSystemID = CameraSystemId;
		FrameData.EvaluatedLocation = FVector3d(TraceTime, 0.0, 0.0);
		FrameData.EvaluatedRotation = FRotator3d(0.0, RecordingTime, 0.0);
		FrameData.EvaluatedFieldOfView = FieldOfView;
		Timeline.AppendEvent(TraceTime, FrameData);
	}
#endif
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayCamerasRecordingScriptingTests,
	"AI.GameplayCameras.EditorTools.CameraRecordings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGameplayCamerasRecordingScriptingTests::RunTest(const FString& Parameters)
{
	using namespace UE::Cameras;
	using namespace UE::Cameras::Tests::RecordingScripting;

	UGameplayCamerasEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UGameplayCamerasEditorSubsystem>() : nullptr;
	if (Subsystem == nullptr)
	{
		AddError(TEXT("The Gameplay Cameras editor subsystem exists"));
		return false;
	}

	for (const TCHAR* Name : { TEXT("GetRecordedCameraEvaluations"), TEXT("GetRecordedCameraEvaluationDetails") })
	{
		const UFunction* Function = UGameplayCamerasEditorSubsystem::StaticClass()->FindFunctionByName(Name);
		if (TestNotNull(Name, Function))
		{
			TestTrue(FString::Printf(TEXT("%s is exposed to Python, not Blueprint"), Name),
				Function->HasMetaData(TEXT("PythonCallable")) && !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
		}
	}

#if UE_GAMEPLAY_CAMERAS_TRACE
	TestEqual(TEXT("A time range that ends before it starts is refused"),
		CaptureScriptErrors([Subsystem]() { Subsystem->GetRecordedCameraEvaluations(2.0, 1.0); }),
		FString(TEXT("StartTime (2.000000) is after EndTime (1.000000)")));
	TestEqual(TEXT("A NaN time is refused"),
		CaptureScriptErrors([Subsystem]() { Subsystem->GetRecordedCameraEvaluations(std::numeric_limits<double>::quiet_NaN(), 1.0); }),
		FString(TEXT("StartTime and EndTime must be numbers, not NaN")));

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (!RewindDebugger || !RewindDebugger->GetAnalysisSessionAsShared())
	{
		const FString NoSession(TEXT("The Rewind Debugger has no recording or opened trace; record one first"));
		TestEqual(TEXT("Evaluations need a Rewind Debugger recording"),
			CaptureScriptErrors([Subsystem]() { Subsystem->GetRecordedCameraEvaluations(0.0, 1.0); }), NoSession);
		TestEqual(TEXT("Evaluation details need a Rewind Debugger recording"),
			CaptureScriptErrors([Subsystem]() { Subsystem->GetRecordedCameraEvaluationDetails(0.0, 0, {}); }), NoSession);
	}
	else
	{
		AddInfo(TEXT("The Rewind Debugger has a session open; the no-session checks are skipped"));
	}

	// The captured text wall: no color tokens and one tab per indent level. Graphics draws are ignored, without a canvas to draw on.
	{
		TStringBuilder<256> Text;
		{
			FCameraDebugRenderer Renderer(Text);
			// An unclosed brace is text, as the canvas draws it, and the lines after it are kept.
			Renderer.AddText(TEXT("{cam_notice}Notice{cam_default} plain {not a token\nNext {line\n"));
			Renderer.AddIndent();
			Renderer.AddText(TEXT("Indented %d"), 1);
			Renderer.NewLine();
			Renderer.NewLine();
			Renderer.AddText(TEXT("After an empty line"));

			FCameraDebugClock Clock;
			Clock.Update(45.0);
			Renderer.DrawClock(Clock, FText::GetEmpty());
			Renderer.DrawLine(FVector3d::ZeroVector, FVector3d::OneVector, FLinearColor::White);
			Renderer.Draw2DLine(FVector2D::ZeroVector, FVector2D::UnitVector, FLinearColor::White);
			TestFalse(TEXT("A capturing renderer has no canvas"), Renderer.HasCanvas());
		}
		TestEqualSensitive(TEXT("The text wall is captured without color tokens, indented with tabs"), FString(Text.ToView()),
			FString(TEXT("Notice plain {not a token\nNext {line\n\tIndented 1\n\n\tAfter an empty line")));
	}

	// A recording's camera evaluations, listed and looked up.
	{
		using UE::Cameras::Private::FindCameraEvaluation;
		using UE::Cameras::Private::GetCameraEvaluations;

		TraceServices::FSlabAllocator Allocator(64 * 1024);
		TraceServices::TPointTimeline<FCameraSystemTraceFrameData> Timeline(Allocator);

		const FString NoEvaluations(TEXT("The Rewind Debugger's recording has no camera evaluations. Camera systems are only recorded "
			"while they are drawn in a viewport, and only when the trace has the CameraSystem channel"));
		TestEqual(TEXT("Listing a recording without camera evaluations raises"),
			CaptureScriptErrors([&Timeline]() { GetCameraEvaluations(Timeline, 0.0, 1.0); }), NoEvaluations);
		TestEqual(TEXT("Looking up an evaluation in a recording without camera evaluations raises"),
			CaptureScriptErrors([&Timeline]() { FindCameraEvaluation(Timeline, 1.0, 1); }), NoEvaluations);

		AddEvaluation(Timeline, 1.0, 0.5, 1, 90.f);
		AddEvaluation(Timeline, 1.1, 0.5, 2, 60.f);
		AddEvaluation(Timeline, 2.0, 1.0, 1, 80.f);
		// A camera system evaluated while its world was paused: same recording time, later trace time.
		AddEvaluation(Timeline, 2.5, 1.0, 1, 70.f);
		AddEvaluation(Timeline, 3.0, 2.0, 1, 50.f);

		const TArray<FGameplayCameraRecordedEvaluation> Evaluations = GetCameraEvaluations(Timeline, 0.75, 1.5);
		if (TestEqual(TEXT("The evaluations within the recording time range are listed"), Evaluations.Num(), 2))
		{
			const FGameplayCameraRecordedEvaluation& First = Evaluations[0];
			TestEqual(TEXT("An evaluation has its recording time"), First.RecordingTime, 1.0);
			TestEqual(TEXT("An evaluation has its trace time"), First.TraceTime, 2.0);
			TestEqual(TEXT("An evaluation has its camera system"), First.CameraSystemId, 1);
			TestEqual(TEXT("An evaluation has its location"), First.Location, FVector(2.0, 0.0, 0.0));
			TestEqual(TEXT("An evaluation has its rotation"), First.Rotation, FRotator(0.0, 1.0, 0.0));
			TestEqual(TEXT("An evaluation has its field of view"), First.FieldOfView, 80.f);
			TestEqual(TEXT("Evaluations are listed in trace order"), Evaluations[1].TraceTime, 2.5);
		}
		TestEqual(TEXT("The time range includes both ends"), GetCameraEvaluations(Timeline, 0.5, 2.0).Num(), 5);

		const FCameraSystemTraceFrameData* Found = FindCameraEvaluation(Timeline, 2.0, 1);
		TestTrue(TEXT("The lookup finds the evaluation traced at the time, even when a later one has the same recording time"),
			Found && Found->EvaluatedFieldOfView == 80.f);
		Found = FindCameraEvaluation(Timeline, Evaluations.Num() == 2 ? Evaluations[1].TraceTime : 0.0, 1);
		TestTrue(TEXT("A listed evaluation's trace time finds it"), Found && Found->EvaluatedFieldOfView == 70.f);
		const FString NotFound(TEXT("use a TraceTime and CameraSystemId from GetRecordedCameraEvaluations"));
		TestTrue(TEXT("A trace time between evaluations raises"),
			CaptureScriptErrors([&Timeline]() { FindCameraEvaluation(Timeline, 2.25, 1); }).EndsWith(NotFound));
		TestEqual(TEXT("A camera system not evaluated at the trace time raises"),
			CaptureScriptErrors([&Timeline]() { FindCameraEvaluation(Timeline, 1.1, 1); }),
			FString(TEXT("The recording has no evaluation of camera system 1 at trace time 1.100000; ")) + NotFound);
	}

	// A recorded evaluation from a build with a camera debug block type this one doesn't have is refused, not asserted on.
	{
		// The buffer start, serializer version and block start tokens of the evaluation trace format, then the block's index and type.
		TArray<uint8> SerializedBlocks;
		FMemoryWriter Writer(SerializedBlocks);
		uint8 BufferStart = 0x11, SerializerVersion = 0x01, BlockStart = 0x22;
		int32 BlockIndex = 0;
		FName BlockTypeName(TEXT("NotACameraDebugBlockType"));
		Writer << BufferStart << SerializerVersion << BlockStart << BlockIndex << BlockTypeName;

		AddExpectedMessage(TEXT("Unknown camera debug block type 'NotACameraDebugBlockType'"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1, false);
		AddExpectedMessage(TEXT("Can't read a recorded camera system evaluation: a debug block is of an unknown type or layout"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1, false);
		FCameraDebugBlockStorage UnreadableStorage;
		TestNull(TEXT("An evaluation with an unknown debug block type reads as null"),
			FCameraSystemTrace::ReadEvaluationTrace(SerializedBlocks, UnreadableStorage));
	}

	// A recorded evaluation whose debug blocks form a cycle is refused: drawing it would never end.
	{
		// One plain debug block, which serializes no payload, followed by its related indices and the end tokens.
		auto WriteSingleBlockTrace = [](const TArray<int32>& ChildrenIndices)
		{
			TArray<uint8> SerializedBlocks;
			FMemoryWriter Writer(SerializedBlocks);
			uint8 BufferStart = 0x11, SerializerVersion = 0x01, BlockStart = 0x22, RelatedIndices = 0x33, BlockEnd = 0x44, BufferEnd = 0x44;
			int32 BlockIndex = 0;
			FName BlockTypeName(TEXT("FCameraDebugBlock"));
			TArray<int32> AttachmentIndices;
			TArray<int32> Children(ChildrenIndices);
			Writer << BufferStart << SerializerVersion << BlockStart << BlockIndex << BlockTypeName << RelatedIndices
				<< AttachmentIndices << Children << BlockEnd << BufferEnd;
			return SerializedBlocks;
		};

		FCameraDebugBlockStorage TreeStorage;
		TestNotNull(TEXT("A single debug block reads as a tree"),
			FCameraSystemTrace::ReadEvaluationTrace(WriteSingleBlockTrace({}), TreeStorage));

		AddExpectedMessage(TEXT("Can't read a recorded camera system evaluation: its debug blocks don't form a tree"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1, false);
		FCameraDebugBlockStorage CycleStorage;
		TestNull(TEXT("A debug block that is its own child reads as null"),
			FCameraSystemTrace::ReadEvaluationTrace(WriteSingleBlockTrace({ 0 }), CycleStorage));
	}

	// A recorded evaluation's debug blocks, drawn for some categories.
	using UE::Cameras::Private::GetCameraDebugBlockText;
	FCameraDebugBlockStorage Storage;
	// FRootCameraDebugBlock, which ReadEvaluationTrace returns, draws nothing itself but is not exported: a plain block stands in.
	FCameraDebugBlock* Root = Storage.BuildDebugBlock<FCameraDebugBlock>();
	AddTitle(Storage, *AddTitle(Storage, *Root, TEXT("nodetree"), TEXT("Nodes")), TEXT("nodetree"), TEXT("Child node"));
	AddTitle(Storage, *AddTitle(Storage, *Root, TEXT("blendstacks"), TEXT("Blend stacks")), TEXT("blendstacks"), TEXT("Blend"));
	AddTitle(Storage, *Root, TEXT("customcategory"), TEXT("Custom"));

	TestEqualSensitive(TEXT("One category shows its blocks only"), GetCameraDebugBlockText(*Root, { TEXT("nodetree") }),
		FString(TEXT("\tNodes\n\t\tChild node\n")));
	TestEqualSensitive(TEXT("Categories are matched ignoring case"), GetCameraDebugBlockText(*Root, { TEXT("BlendStacks") }),
		FString(TEXT("\tBlend stacks\n\t\tBlend\n")));
	TestEqualSensitive(TEXT("A category that only this evaluation's blocks name is known"), GetCameraDebugBlockText(*Root, { TEXT("customcategory") }),
		FString(TEXT("\tCustom\n")));
	TestEqualSensitive(TEXT("No categories means all of them"), GetCameraDebugBlockText(*Root, {}),
		FString(TEXT("\tNodes\n\t\tChild node\n\tBlend stacks\n\t\tBlend\n\tCustom\n")));
	const FString UnknownCategoryError = CaptureScriptErrors([Root]() { GetCameraDebugBlockText(*Root, { TEXT("nodetrees") }); });
	TestTrue(TEXT("An unknown category is refused, listing the known ones"),
		UnknownCategoryError.StartsWith(TEXT("'nodetrees' is not a camera debug category; use one of: ")) && UnknownCategoryError.Contains(TEXT("customcategory")));

	Storage.DestroyDebugBlocks();
#else
	TestEqual(TEXT("Without camera tracing, reading recorded evaluations raises"),
		CaptureScriptErrors([Subsystem]() { Subsystem->GetRecordedCameraEvaluations(0.0, 1.0); }),
		FString(TEXT("Camera system tracing is compiled out of this build")));
#endif  // UE_GAMEPLAY_CAMERAS_TRACE

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && >=6.0.0
