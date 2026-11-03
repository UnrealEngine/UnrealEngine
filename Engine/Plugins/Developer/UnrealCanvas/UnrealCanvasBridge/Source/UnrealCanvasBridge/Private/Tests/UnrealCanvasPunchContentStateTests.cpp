// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "HolePunch/UnrealCanvasHolePunchBinding.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::UnrealCanvasBridge::Tests::PunchContentState
{
	const TCHAR* ChestRect = TEXT("{\"seq\":1,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,\"view\":\"mesh\",\"file\":\"C:/blobs/aa/aa/aa11/chest.glb\",\"hash\":\"aa11\"}");
	const TCHAR* ChestSig = TEXT("mesh|C:/blobs/aa/aa/aa11/chest.glb|aa11");
	const TCHAR* FishRect = TEXT("{\"seq\":2,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,\"view\":\"mesh\",\"file\":\"C:/blobs/bb/bb/bb22/fish.glb\",\"hash\":\"bb22\"}");
	const TCHAR* FishSig = TEXT("mesh|C:/blobs/bb/bb/bb22/fish.glb|bb22");
	const TCHAR* NoTargetRect = TEXT("{\"seq\":3,\"x\":0,\"y\":0,\"w\":0,\"h\":0,\"dpr\":1,\"vis\":false,\"view\":\"\",\"file\":\"\",\"hash\":\"\"}");
	const TCHAR* NoFileRect = TEXT("{\"seq\":4,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,\"view\":\"mesh\",\"file\":\"\",\"hash\":\"\"}");
	// A Windows path, so the reply's file has to survive JSON escaping.
	const TCHAR* ClipARect = TEXT("{\"seq\":5,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,\"view\":\"video\",\"file\":\"C:\\\\clips\\\\a.mp4\",\"hash\":\"cc33\"}");
	const TCHAR* ClipAFile = TEXT("C:\\clips\\a.mp4");
	const TCHAR* ClipASig = TEXT("video|C:\\clips\\a.mp4|cc33");
	const TCHAR* ClipBRect = TEXT("{\"seq\":6,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,\"view\":\"video\",\"file\":\"C:/clips/b.mp4\",\"hash\":\"dd44\"}");
	const TCHAR* CarryToClipB = TEXT("{\"op\":\"carry\",\"files\":[\"C:/clips/b.mp4\"]}");

	/** A string field of a GetContentState reply, "" when the reply is empty or lacks it. */
	FString FieldOf(const FString& Json, const TCHAR* Name)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		FString Value;
		if (FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid())
		{
			Object->TryGetStringField(Name, Value);
		}
		return Value;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchContentState,
	"UnrealCanvas.HolePunch.ContentState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchContentState::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasBridge::Tests::PunchContentState;

	TStrongObjectPtr<UUnrealCanvasHolePunchBinding> Binding(NewObject<UUnrealCanvasHolePunchBinding>());
	TestEqual(TEXT("No target answers nothing"), Binding->GetContentState(), FString());

	Binding->SetRect(ChestRect);
	const FString Pending = Binding->GetContentState();
	TestEqual(TEXT("A new target is pending"), FieldOf(Pending, TEXT("state")), FString(TEXT("pending")));
	TestEqual(TEXT("The reply names the target's view"), FieldOf(Pending, TEXT("view")), FString(TEXT("mesh")));
	TestEqual(TEXT("The reply names the target's file"), FieldOf(Pending, TEXT("file")), FString(TEXT("C:/blobs/aa/aa/aa11/chest.glb")));
	TestEqual(TEXT("The reply names the target's hash"), FieldOf(Pending, TEXT("hash")), FString(TEXT("aa11")));

	Binding->SetContentReadySignature(ChestSig);
	TestEqual(TEXT("Applied content is ready"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("ready")));

	Binding->SetRect(FishRect);
	TestEqual(TEXT("Another target is pending, not the last one's ready"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("pending")));

	Binding->SetContentFailedSignature(FishSig);
	TestEqual(TEXT("A failed attempt is failed"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("failed")));

	// A tier can come back to a target without trying it again (a remount gap
	// sends no target for a frame): only a new attempt clears the failure.
	Binding->SetRect(NoTargetRect);
	Binding->SetRect(FishRect);
	TestEqual(TEXT("A failed target back with no new attempt is still failed"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("failed")));
	Binding->ClearContentFailedSignature(ChestSig);
	TestEqual(TEXT("Another target's attempt leaves the failure"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("failed")));
	Binding->ClearContentFailedSignature(FishSig);
	TestEqual(TEXT("A new attempt is pending"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("pending")));
	Binding->SetContentFailedSignature(FishSig);
	TestEqual(TEXT("The new attempt failing is failed again"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("failed")));
	Binding->SetContentReadySignature(FishSig);
	TestEqual(TEXT("Content ready after a failure is ready"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("ready")));

	Binding->SetRect(ClipARect);
	TestEqual(TEXT("A Windows path comes back intact"), FieldOf(Binding->GetContentState(), TEXT("file")), FString(ClipAFile));
	Binding->SetContentReadySignature(ClipASig);
	Binding->MediaControl(CarryToClipB);
	Binding->SetRect(ClipBRect);
	TestEqual(TEXT("A carried switch holds the old picture, so it is ready"), FieldOf(Binding->GetContentState(), TEXT("state")), FString(TEXT("ready")));

	Binding->SetRect(NoFileRect);
	TestEqual(TEXT("A view with no file answers nothing"), Binding->GetContentState(), FString());
	Binding->SetRect(NoTargetRect);
	TestEqual(TEXT("Losing the target answers nothing"), Binding->GetContentState(), FString());
	return true;
}

#endif // WITH_AUTOMATION_TESTS
