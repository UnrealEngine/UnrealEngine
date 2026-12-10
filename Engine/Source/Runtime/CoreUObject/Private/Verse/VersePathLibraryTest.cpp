// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/VersePath.h"
#include "Misc/OutputDeviceNull.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "Verse/VersePathLibrary.h"

BEGIN_DEFINE_SPEC(FVersePathReflectionSpec, "System.CoreUObject.VersePath",
	EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)
	UScriptStruct* Struct = nullptr;
END_DEFINE_SPEC(FVersePathReflectionSpec)

void FVersePathReflectionSpec::Define()
{
	BeforeEach([this]()
	{
		Struct = TBaseStructure<UE::Core::FVersePath>::Get();
	});

	It("is reflected as /Script/CoreUObject.VersePath, sized like the C++ class and exposed to Python", [this]()
	{
		if (!TestNotNull("Struct", Struct))
		{
			return;
		}
		TestEqual("Name", Struct->GetName(), FString(TEXT("VersePath")));
		TestEqual("Size", Struct->GetStructureSize(), int32(sizeof(UE::Core::FVersePath)));
		TestTrue("Has native struct ops", Struct->GetCppStructOps() != nullptr);
#if WITH_METADATA
		TestTrue("PythonType", Struct->HasMetaData(TEXT("PythonType")));
#endif
	});

	It("round-trips through property text and keeps the case of the domain on import", [this]()
	{
		UE::Core::FVersePath VersePath;
		TestTrue("Made", UE::Core::FVersePath::TryMake(VersePath, TEXTVIEW("/username@domain.com/MyModule/MyClass")));

		FString Exported;
		Struct->ExportText(Exported, &VersePath, nullptr, nullptr, PPF_None, nullptr);
		TestEqual("Exported", Exported, VersePath.ToString());

		UE::Core::FVersePath Imported;
		FOutputDeviceNull ErrorText;
		TestNotNull("Imported", Struct->ImportText(TEXT("/USERNAME@domain.com/MyModule/MyClass"), &Imported, nullptr, PPF_None, &ErrorText, Struct->GetName()));
		TestTrue("Same path", Imported == VersePath);
		TestEqualSensitive("Imported keeps its case", Imported.ToString(), FString(TEXT("/USERNAME@domain.com/MyModule/MyClass")));
	});

	It("imports a quoted path and an empty one", [this]()
	{
		UE::Core::FVersePath Imported;
		FOutputDeviceNull ErrorText;
		TestNotNull("Quoted imported", Struct->ImportText(TEXT("\"/domain.com/Quoted\""), &Imported, nullptr, PPF_None, &ErrorText, Struct->GetName()));
		TestEqual("Quoted path", Imported.ToString(), FString(TEXT("/domain.com/Quoted")));

		TestNotNull("Empty imported", Struct->ImportText(TEXT(""), &Imported, nullptr, PPF_None, &ErrorText, Struct->GetName()));
		TestFalse("Empty holds no path", Imported.IsValid());
	});

	It("refuses to import a path that does not follow the grammar", [this]()
	{
		UE::Core::FVersePath Imported;
		FOutputDeviceNull ErrorText;
		TestNull("Rejected", Struct->ImportText(TEXT("/username@domain.com/1Module"), &Imported, nullptr, PPF_None, &ErrorText, Struct->GetName()));
		TestFalse("Nothing imported", Imported.IsValid());
	});

	It("exports an empty Verse path as nothing, or as a quoted empty string when delimited, and both import as empty", [this]()
	{
		const UE::Core::FVersePath Empty;
		FString Exported;
		Struct->ExportText(Exported, &Empty, nullptr, nullptr, PPF_None, nullptr);
		TestEqual("Exported", Exported, FString());

		FString ExportedDelimited;
		Struct->ExportText(ExportedDelimited, &Empty, nullptr, nullptr, PPF_Delimited, nullptr);
		TestEqual("Exported delimited", ExportedDelimited, FString(TEXT("\"\"")));

		for (const FString& Text : { Exported, ExportedDelimited })
		{
			UE::Core::FVersePath Imported;
			TestTrue("Made", UE::Core::FVersePath::TryMake(Imported, TEXTVIEW("/domain.com/MyModule")));
			FOutputDeviceNull ErrorText;
			TestNotNull("Imported", Struct->ImportText(*Text, &Imported, nullptr, PPF_None, &ErrorText, Struct->GetName()));
			TestFalse("Empty holds no path", Imported.IsValid());
		}
	});

	It("refuses to import a quoted path with no closing quote", [this]()
	{
		UE::Core::FVersePath Imported;
		FOutputDeviceNull ErrorText;
		TestNull("Rejected", Struct->ImportText(TEXT("\"/domain.com/MyModule"), &Imported, nullptr, PPF_None, &ErrorText, Struct->GetName()));
		TestFalse("Nothing imported", Imported.IsValid());
	});

	It("compares through the struct ops like operator==, ignoring the case of the domain", [this]()
	{
		UE::Core::FVersePath A;
		UE::Core::FVersePath ACopy;
		UE::Core::FVersePath B;
		UE::Core::FVersePath C;
		TestTrue("A", UE::Core::FVersePath::TryMake(A, TEXTVIEW("/username@domain.com/Module")));
		TestTrue("A copy", UE::Core::FVersePath::TryMake(ACopy, TEXTVIEW("/username@domain.com/Module")));
		TestTrue("B", UE::Core::FVersePath::TryMake(B, TEXTVIEW("/USERNAME@domain.com/Module")));
		TestTrue("C", UE::Core::FVersePath::TryMake(C, TEXTVIEW("/username@domain.com/module")));
		TestTrue("Identical", Struct->CompareScriptStruct(&A, &ACopy, PPF_None));
		TestTrue("Domain case differs, equal", A == B);
		TestTrue("Domain case differs, identical", Struct->CompareScriptStruct(&A, &B, PPF_None));
		TestFalse("Different", Struct->CompareScriptStruct(&A, &C, PPF_None));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
