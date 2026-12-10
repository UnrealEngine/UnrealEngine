// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "IAssetTools.h"
#include "MetasoundEditorLiteralValue.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundSettings.h"
#include "MetasoundSource.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

BEGIN_DEFINE_SPEC(
	FMetaSoundEditorLiteralValueSpec,
	TEXT("Audio.Editor.MetaSoundEditor.LiteralValue"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	const FName FloatType = TEXT("Float");
	const FName IntType = TEXT("Int32");
	const FName WaveType = TEXT("WaveAsset");
	const FName WaveArrayType = TEXT("WaveAsset:Array");

	void ExpectRejected(const FString& Value, FName DataType, const FString& ExpectedError = FString())
	{
		FMetasoundFrontendLiteral Literal;
		FString Error;
		TestFalse(FString::Printf(TEXT("'%s' as %s parses"), *Value, *DataType.ToString()),
			Metasound::Editor::TryParseLiteralValue(Value, DataType, Literal, Error));
		if (!ExpectedError.IsEmpty())
		{
			TestTrue(FString::Printf(TEXT("Error '%s' names the reason"), *Error), Error.Contains(ExpectedError));
		}
	}

	TStrongObjectPtr<USoundWave> Wave;
	TStrongObjectPtr<UMetaSoundSource> MetaSound;

END_DEFINE_SPEC(FMetaSoundEditorLiteralValueSpec)

void FMetaSoundEditorLiteralValueSpec::Define()
{
	BeforeEach([this]()
	{
		Wave.Reset(NewObject<USoundWave>(GetTransientPackage()));
		MetaSound.Reset(NewObject<UMetaSoundSource>(GetTransientPackage()));
	});

	AfterEach([this]()
	{
		Wave.Reset();
		MetaSound.Reset();
	});

	Describe(TEXT("TryParseLiteralValue"), [this]()
	{
		It(TEXT("reads a Sound Wave path as a WaveAsset"), [this]()
		{
			FMetasoundFrontendLiteral Literal;
			FString Error;
			UObject* Parsed = nullptr;
			if (TestTrue(TEXT("Parses"), Metasound::Editor::TryParseLiteralValue(Wave->GetPathName(), WaveType, Literal, Error))
				&& TestTrue(TEXT("Is an object"), Literal.TryGet(Parsed)))
			{
				TestEqual(TEXT("Object"), Parsed, static_cast<UObject*>(Wave.Get()));
			}
		});

		It(TEXT("rejects a MetaSound Source as a WaveAsset, though it is a Sound Wave subclass"), [this]()
		{
			ExpectRejected(MetaSound->GetPathName(), WaveType, TEXT("is a MetaSoundSource. A WaveAsset value must be a SoundWave, not a subclass."));
		});

		It(TEXT("rejects an object of an unrelated class as a WaveAsset"), [this]()
		{
			ExpectRejected(GetDefault<UMetaSoundSettings>()->GetPathName(), WaveType, TEXT("is a MetaSoundSettings. A WaveAsset value must be a SoundWave."));
		});

		It(TEXT("rejects an asset the current user can't see, as if it were missing"), [this]()
		{
			UPackage* Package = CreatePackage(TEXT("/Temp/MetaSoundEditorLiteralValueTest/HiddenWave"));
			USoundWave* HiddenWave = NewObject<USoundWave>(Package, TEXT("HiddenWave"), RF_Public | RF_Standalone);
			ON_SCOPE_EXIT
			{
				HiddenWave->ClearFlags(RF_Public | RF_Standalone);
				HiddenWave->MarkAsGarbage();
			};

			FMetasoundFrontendLiteral Literal;
			FString Error;
			TestTrue(TEXT("Visible asset parses"), Metasound::Editor::TryParseLiteralValue(HiddenWave->GetPathName(), WaveType, Literal, Error));

			const FName PermissionOwner("MetaSoundEditorLiteralValueTest");
			const TSharedRef<FNamePermissionList> AssetPermissions = IAssetTools::Get().GetAssetPermissionList();
			AssetPermissions->AddDenyListItem(PermissionOwner, Package->GetFName());
			ON_SCOPE_EXIT { AssetPermissions->UnregisterOwner(PermissionOwner); };
			ExpectRejected(HiddenWave->GetPathName(), WaveType, TEXT("No asset at"));
		});

		It(TEXT("rejects a WaveAsset array holding a MetaSound Source"), [this]()
		{
			ExpectRejected(FString::Printf(TEXT("[\"%s\", \"%s\"]"), *Wave->GetPathName(), *MetaSound->GetPathName()), WaveArrayType,
				TEXT("is a MetaSoundSource. A WaveAsset value must be a SoundWave, not a subclass."));
		});

		It(TEXT("reads exponent floats"), [this]()
		{
			for (const TPair<FString, float>& Case : TArray<TPair<FString, float>>{
				{ TEXT("1e-5"), 1e-5f }, { TEXT("-2.5E+6"), -2.5e6f }, { TEXT(".5"), 0.5f }, { TEXT("3"), 3.0f } })
			{
				FMetasoundFrontendLiteral Literal;
				FString Error;
				float Parsed = 0.0f;
				if (TestTrue(Case.Key + TEXT(" parses"), Metasound::Editor::TryParseLiteralValue(Case.Key, FloatType, Literal, Error))
					&& TestTrue(Case.Key + TEXT(" is a float"), Literal.TryGet(Parsed)))
				{
					TestEqual(Case.Key, Parsed, Case.Value);
				}
			}
		});

		It(TEXT("rejects a float with no digits in a part"), [this]()
		{
			for (const TCHAR* Value : { TEXT("1e-"), TEXT("1e+"), TEXT("1e"), TEXT("-e5"), TEXT("e5"), TEXT("-"), TEXT("+"), TEXT(".") })
			{
				ExpectRejected(Value, FloatType);
			}
		});

		It(TEXT("rejects an integer with no digits"), [this]()
		{
			for (const TCHAR* Value : { TEXT("-"), TEXT("+") })
			{
				ExpectRejected(Value, IntType);
			}
		});
	});
}

#endif
