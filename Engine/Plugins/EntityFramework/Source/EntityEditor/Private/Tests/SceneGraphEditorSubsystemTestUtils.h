// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Blueprint/BlueprintExceptionInfo.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "SceneGraph/SceneGraphEditorSubsystem.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#include "SceneGraphEditorSubsystemTestUtils.generated.h"

/** Transient fixture for the inspection specs: its class default object carries public field access, and TestValue is reflected. */
UCLASS()
class USceneGraphEditorSubsystemTestSubobject : public UBaseVerseSubobject
{
	GENERATED_BODY()

public:
	USceneGraphEditorSubsystemTestSubobject()
	{
		UE::AccessSpecifier::SetOwningFieldAccessSpecifier(this, FVerseAccessSpecifier(EVerseAccessLevel::Public));
	}

	UPROPERTY()
	int32 TestValue = 7;
};

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SceneGraphEditorSubsystem::Tests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** The live subsystem the tools run on, or null outside the editor. */
	inline USceneGraphEditorSubsystem* GetSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<USceneGraphEditorSubsystem>() : nullptr;
	}

	/** Collects the errors the tools raise for as long as it lives. */
	class FRaisedErrors
	{
	public:
		FRaisedErrors()
		{
			ScriptExceptionHandle = FBlueprintCoreDelegates::OnScriptException.AddRaw(this, &FRaisedErrors::OnScriptException);
		}

		~FRaisedErrors()
		{
			FBlueprintCoreDelegates::OnScriptException.Remove(ScriptExceptionHandle);
		}

		FRaisedErrors(const FRaisedErrors&) = delete;
		FRaisedErrors& operator=(const FRaisedErrors&) = delete;

		// RaiseScriptError reports nothing outside a script frame. A call through Python or MCP always runs
		// in one, a direct C++ call does not, so this opens one on the subsystem around Call. The raise reads
		// only the description, so any of the subsystem's functions will do as the frame's node.
		void CaptureErrorsIn(TFunctionRef<void()> Call)
		{
			USceneGraphEditorSubsystem* Subsystem = GetSubsystem();
			UFunction* FrameFunction = USceneGraphEditorSubsystem::StaticClass()->FindFunctionByName(
				GET_FUNCTION_NAME_CHECKED(USceneGraphEditorSubsystem, ListEntities));
			check(Subsystem && FrameFunction);
			FFrame Frame(Subsystem, FrameFunction, nullptr);
			Call();
		}

		/** Every description raised so far, one per line. */
		const FString& GetErrors() const
		{
			return Errors;
		}

	private:
		void OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
		{
			if (!Errors.IsEmpty())
			{
				Errors += TEXT("\n");
			}
			Errors += Info.GetDescription().ToString();
		}

		FString Errors;
		FDelegateHandle ScriptExceptionHandle;

		// Other listeners, such as the Python plugin, defer to a claimed exception instead of reacting to it.
		FScopedClaimScriptException ScriptExceptionClaim;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
