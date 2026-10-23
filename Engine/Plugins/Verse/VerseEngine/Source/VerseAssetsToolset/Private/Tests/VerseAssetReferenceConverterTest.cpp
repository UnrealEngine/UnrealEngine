// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/VerseAssetReferenceConverterTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor/EditorEngine.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/ToolsetJsonConverter.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "VerseAssetEditorUtils.h"
#include "VerseString.h"
#include "VerseVM/VVMNames.h"

namespace VerseAssetReferenceConverterTests
{
	constexpr EAutomationTestFlags TestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;

	// Engine content, present in every editor configuration, so the specs need no project.
	const FString MaterialPath = TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial");
	const FString OtherMaterialPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");
	const FString TexturePath = TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture");
	const FString SoundPath = TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise");
	const FString OtherSoundPath = TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing");

	const FName AssetRefName = GET_MEMBER_NAME_CHECKED(UVerseAssetReferenceTestObject, AssetRef);
	const FName OptionalAssetRefName = GET_MEMBER_NAME_CHECKED(UVerseAssetReferenceTestObject, OptionalAssetRef);
	const FName AssetRefsName = GET_MEMBER_NAME_CHECKED(UVerseAssetReferenceTestObject, AssetRefs);
	const FName PlainObjectName = GET_MEMBER_NAME_CHECKED(UVerseAssetReferenceTestObject, PlainObject);

	FString RefValue(const FString& Path)
	{
		return FString::Printf(TEXT("{\"refPath\": \"%s\"}"), *Path);
	}

	FString FieldJson(FName Field, const FString& Value)
	{
		return FString::Printf(TEXT("{\"%s\": %s}"), *Field.ToString(), *Value);
	}

	// Every shape that clears a reference: a null value, a null refPath and an empty one.
	TArray<FString> ClearValues()
	{
		return { FString(TEXT("null")), FString(TEXT("{\"refPath\": null}")), RefValue(FString()) };
	}

	TSharedPtr<FJsonObject> ParseJson(const FString& Json)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		FJsonSerializer::Deserialize(Reader, Object);
		return Object;
	}

	TSharedPtr<FJsonValue> ParseJsonValue(const FString& Json)
	{
		const TSharedPtr<FJsonObject> Wrapped = ParseJson(FString::Printf(TEXT("{\"value\": %s}"), *Json));
		return Wrapped.IsValid() ? Wrapped->TryGetField(TEXT("value")) : nullptr;
	}

	// Always passes or always refuses as GEditor's asset reference filter for the guard's lifetime. UEFN's own filter
	// refuses engine content, the only content a project-less spec can bind, so the binding specs force a pass.
	class FFixedVerdictAssetReferenceFilter : public IAssetReferenceFilter
	{
	public:
		explicit FFixedVerdictAssetReferenceFilter(bool bInPasses) : bPasses(bInPasses) {}

		virtual bool PassesFilter(const FAssetData& AssetData, FText* OutOptionalFailureReason = nullptr) const override
		{
			return bPasses;
		}

	private:
		bool bPasses = true;
	};

	struct FScopedAssetReferenceFilter
	{
		explicit FScopedAssetReferenceFilter(bool bPasses)
			: Original(GEditor->OnMakeAssetReferenceFilter())
		{
			GEditor->OnMakeAssetReferenceFilter().BindLambda(
				[bPasses](const FAssetReferenceFilterContext&) -> TSharedPtr<IAssetReferenceFilter>
				{
					return MakeShared<FFixedVerdictAssetReferenceFilter>(bPasses);
				});
		}

		~FScopedAssetReferenceFilter()
		{
			GEditor->OnMakeAssetReferenceFilter() = Original;
		}

		UEditorEngine::FOnMakeAssetReferenceFilter Original;
	};

	// Parameters of the stand-in reflected material classes below.  Tint_Amount is an accessor backing store, so its
	// underscore also exercises the name decoding that matches parameters across classes.
	const FName RoughnessName(TEXT("Roughness"));
	const FName OtherParamName(TEXT("Other"));
	const FName UnrelatedParamName(TEXT("Unrelated"));

	FName AccessorStorageName(FStringView VerseName)
	{
		return FName(Verse::Names::VersePropToUEName(VerseName) + TEXT("__Internal"));
	}

	FName TintAmountName()
	{
		return AccessorStorageName(TEXT("Tint_Amount"));
	}

	// TVal has no assignment, as nothing native is meant to write a Verse field, so the fixture replaces it in place.
	void SetBoundMaterialPath(verse::material& ClassDefaultObject, const FString& BoundMaterialPath)
	{
		TVal<verse::string>& BoundPathField = ClassDefaultObject.MaterialPath;
		BoundPathField.~TVal<verse::string>();
		new (&BoundPathField) TVal<verse::string>(FStringToVerseString(BoundMaterialPath));
	}

	/**
	 * A stand-in for the class a Verse compile generates for one material, which project-less specs have no other way to
	 * get.  Plain params are @editable floats, as reflected with getters and setters disabled; accessor params are the
	 * non-editable "<mangled name>__Internal" backing stores reflected with them enabled.  The class is bound to its
	 * material through the CDO's MaterialPath, the same fallback the lookups use for a freshly compiled class.  Pair with
	 * RetireReflectedMaterialClass, so the binding doesn't outlive the spec.
	 */
	UClass* NewReflectedMaterialClass(const FString& BoundMaterialPath, TConstArrayView<FName> PlainParams, TConstArrayView<FName> AccessorParams)
	{
		UClass* SuperClass = verse::material::StaticClass();
		UClass* TestClass = NewObject<UClass>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UClass::StaticClass(), TEXT("VerseAssetReferenceTestMaterial")), RF_Public | RF_Transient);

		// Simulate creation as a non-native type, as in SubobjectInstancingTest
		TestClass->ClassFlags |= (SuperClass->ClassFlags & CLASS_Inherit) | CLASS_CompiledFromBlueprint;
		TestClass->ClassCastFlags |= SuperClass->ClassCastFlags;

		FField::FLinkedListBuilder PropertyListBuilder(&TestClass->ChildProperties);
		const auto AddFloatProperty = [TestClass, &PropertyListBuilder](FName Name, EPropertyFlags Flags)
		{
			FFloatProperty* Property = new FFloatProperty(TestClass, Name);
			Property->SetPropertyFlags(Flags);
			PropertyListBuilder.AppendNoTerminate(*Property);
		};
		for (FName Name : PlainParams)
		{
			AddFloatProperty(Name, CPF_Edit);
		}
		for (FName Name : AccessorParams)
		{
			AddFloatProperty(Name, CPF_None);
		}

		TestClass->SetSuperStruct(SuperClass);
		TestClass->Bind();
		TestClass->StaticLink(/*bRelinkExistingProperties*/ true);
		TestClass->AssembleReferenceTokenStream();

		verse::material* ClassDefaultObject = CastChecked<verse::material>(TestClass->GetDefaultObject(/*bCreateIfNeeded*/ true));
		SetBoundMaterialPath(*ClassDefaultObject, BoundMaterialPath);
		TestClass->AddToRoot();
		return TestClass;
	}

	// Unbinds the class and marks it superseded, which the lookups skip, so it never matches anything again.
	void RetireReflectedMaterialClass(UClass* TestClass)
	{
		if (verse::material* ClassDefaultObject = Cast<verse::material>(TestClass->GetDefaultObject(/*bCreateIfNeeded*/ false)))
		{
			SetBoundMaterialPath(*ClassDefaultObject, FString());
		}
		TestClass->ClassFlags |= CLASS_NewerVersionExists;
		TestClass->RemoveFromRoot();
	}

	UVerseAssetPtr* NewParamWrapper(UObject* Outer, const UClass* WrapperClass, const FString& AssetPath)
	{
		return UE::VerseAssetsEditor::NewVerseAsset(Outer, WrapperClass, FAssetData(FSoftObjectPath(AssetPath).TryLoad()));
	}

	// -1 when the wrapper has no such float, so a missing param can't pass for a zeroed one.
	float GetFloatParam(const UObject* Wrapper, FName PropertyName)
	{
		const FFloatProperty* Property = Wrapper ? CastField<FFloatProperty>(Wrapper->GetClass()->FindPropertyByName(PropertyName)) : nullptr;
		return Property ? Property->GetPropertyValue_InContainer(Wrapper) : -1.0f;
	}

	void SetFloatParam(UObject* Wrapper, FName PropertyName, float Value)
	{
		CastFieldChecked<FFloatProperty>(Wrapper->GetClass()->FindPropertyByName(PropertyName))->SetPropertyValue_InContainer(Wrapper, Value);
	}
}

BEGIN_DEFINE_SPEC(FVerseAssetReferenceConverterSpec, "AIAssistant.Toolsets.VerseEngine.AssetReferences", VerseAssetReferenceConverterTests::TestFlags)

	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;

	/** Stand-in reflected material classes made by the current spec, retired after it. */
	TArray<UClass*> ReflectedMaterialClasses;

	UClass* NewReflectedMaterialClass(const FString& BoundMaterialPath, TConstArrayView<FName> PlainParams, TConstArrayView<FName> AccessorParams = {})
	{
		UClass* TestClass = VerseAssetReferenceConverterTests::NewReflectedMaterialClass(BoundMaterialPath, PlainParams, AccessorParams);
		ReflectedMaterialClasses.Add(TestClass);
		return TestClass;
	}

	void ExpectNoException()
	{
		check(ExceptionHandler.IsValid());
		TestEqual(TEXT("Error"), *ExceptionHandler->GetException(), TEXT(""));
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	}

	void ExpectExceptionContains(const FString& ErrorMessage)
	{
		check(ExceptionHandler.IsValid());
		TestTrue(*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage), ExceptionHandler->GetException().Contains(ErrorMessage));
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	}

	// A fresh store, not the class default object: the converter outers every wrapper it creates to the store.
	UVerseAssetReferenceTestObject* NewStore()
	{
		return NewObject<UVerseAssetReferenceTestObject>();
	}

	FProperty* FieldProperty(FName Field)
	{
		return UVerseAssetReferenceTestObject::StaticClass()->FindPropertyByName(Field);
	}

	TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> ConverterFor(FName Field)
	{
		UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
		return Registry ? Registry->GetConverterForProperty(FieldProperty(Field)) : nullptr;
	}

	// Null, after a failed assertion, when another converter owns the field: the built-in one asserts on an optional property.
	TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> VerseConverterFor(FName Field)
	{
		const TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> Converter = ConverterFor(Field);
		const FString Name = Converter.IsValid() ? Converter->GetName() : FString();
		return TestEqual(TEXT("Converter resolved"), Name, FString(TEXT("VerseAssetReferenceConverter"))) ? Converter : nullptr;
	}

	bool Write(UVerseAssetReferenceTestObject* Store, const FString& PropertiesJson)
	{
		check(ExceptionHandler.IsValid());
		bool bWritten = false;
		ExceptionHandler->CaptureErrorsIn([Store, &PropertiesJson, &bWritten]()
		{
			bWritten = UToolsetLibrary::SetObjectProperties(Store, PropertiesJson);
		});
		return bWritten;
	}

	bool WriteField(UVerseAssetReferenceTestObject* Store, FName Field, const FString& Value)
	{
		return Write(Store, VerseAssetReferenceConverterTests::FieldJson(Field, Value));
	}

	/** The full exception text of the last WriteRefused, for assertions on the library's summary line. */
	FString LastRefusal;

	// A write the converter must refuse with ErrorMessage. The refusal and the library's "could not set"
	// summary each log a warning, registered here as expected so they do not count against the spec.
	// A log line is credited to the first expected message it matches, so ErrorMessage must not also
	// match the summary, which quotes the expected shape and so contains "refPath".
	bool WriteRefused(UVerseAssetReferenceTestObject* Store, FName Field, const FString& Value, const FString& ErrorMessage)
	{
		AddExpectedMessagePlain(ErrorMessage, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessagePlain(TEXT("could not set"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const bool bWritten = WriteField(Store, Field, Value);
		LastRefusal = ExceptionHandler->GetException();
		ExpectExceptionContains(ErrorMessage);
		return bWritten;
	}

	TSharedPtr<FJsonObject> Read(const UVerseAssetReferenceTestObject* Store, FName Field)
	{
		check(ExceptionHandler.IsValid());
		FString Json;
		ExceptionHandler->CaptureErrorsIn([Store, Field, &Json]()
		{
			Json = UToolsetLibrary::GetObjectProperties(Store, { Field });
		});
		ExpectNoException();
		return VerseAssetReferenceConverterTests::ParseJson(Json);
	}

	// The refPath the library reads back for the field, unset when it reads back null or absent.
	TOptional<FString> ReadRefPath(const UVerseAssetReferenceTestObject* Store, FName Field)
	{
		const TSharedPtr<FJsonObject> Parsed = Read(Store, Field);
		const TSharedPtr<FJsonObject>* Reference = nullptr;
		FString RefPath;
		if (!Parsed.IsValid() ||
			!Parsed->TryGetObjectField(Field.ToString(), Reference) ||
			!(*Reference)->TryGetStringField(TEXT("refPath"), RefPath))
		{
			return {};
		}
		return RefPath;
	}

	// Whether the read named the field at all, so an unset check cannot also pass on a read that dropped it.
	bool ReportsField(const UVerseAssetReferenceTestObject* Store, FName Field)
	{
		const TSharedPtr<FJsonObject> Parsed = Read(Store, Field);
		return Parsed.IsValid() && Parsed->HasField(Field.ToString());
	}

	int32 CountWrappersOwnedBy(const UObject* Store)
	{
		int32 Count = 0;
		ForEachObjectWithOuter(Store, [&Count](UObject* SubObject)
		{
			Count += SubObject->IsA<UVerseAssetPtr>() ? 1 : 0;
		}, EGetObjectsFlags::None);
		return Count;
	}

	// A wrapper bound to the asset that no store owns, the shape a Verse default shared through a class default object takes.
	UVerseAssetPtr* NewSharedWrapper(const FString& AssetPath)
	{
		UVerseAssetPtr* Wrapper = NewObject<UVerseAssetPtr>(GetTransientPackage());
		Wrapper->SetFromAsset(FAssetData(FSoftObjectPath(AssetPath).TryLoad()));
		return Wrapper;
	}

END_DEFINE_SPEC(FVerseAssetReferenceConverterSpec)

void FVerseAssetReferenceConverterSpec::Define()
{
	using namespace VerseAssetReferenceConverterTests;

	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	AfterEach([this]()
	{
		if (ExceptionHandler.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("Registration"), [this]()
	{
		It(TEXT("is the converter the registry resolves for an asset field, ahead of the built-in reference converter"), [this]()
		{
			const TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> Plain = ConverterFor(AssetRefName);
			const TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> Optional = ConverterFor(OptionalAssetRefName);
			const TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> Other = ConverterFor(PlainObjectName);
			TestEqual(TEXT("Plain asset field"), Plain.IsValid() ? Plain->GetName() : FString(), FString(TEXT("VerseAssetReferenceConverter")));
			TestEqual(TEXT("Optional asset field"), Optional.IsValid() ? Optional->GetName() : FString(), FString(TEXT("VerseAssetReferenceConverter")));
			TestEqual(TEXT("Plain object field stays with the built-in converter"), Other.IsValid() ? Other->GetName() : FString(), FString(TEXT("ReferenceConverter")));
		});
	});

	Describe(TEXT("Schema and default"), [this]()
	{
		It(TEXT("describes a field by the asset class it accepts and the refPath it takes, not by the wrapper class"), [this]()
		{
			const TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> Converter = VerseConverterFor(AssetRefName);
			if (!Converter.IsValid())
			{
				return;
			}
			for (const FName Field : { AssetRefName, OptionalAssetRefName })
			{
				const TSharedPtr<FJsonObject> Schema = Converter->PropertyToJsonSchema(FieldProperty(Field));
				const TSharedPtr<FJsonObject>* Properties = nullptr;
				const TSharedPtr<FJsonObject>* RefPath = nullptr;
				const bool bDescribed = Schema.IsValid() &&
					Schema->TryGetObjectField(TEXT("properties"), Properties) &&
					(*Properties)->TryGetObjectField(TEXT("refPath"), RefPath);
				if (!TestTrue(*FString::Printf(TEXT("%s is described as a refPath object"), *Field.ToString()), bDescribed) || !RefPath)
				{
					continue;
				}
				TestEqual(TEXT("refPath is a string"), (*RefPath)->GetStringField(TEXT("type")), FString(TEXT("string")));
				// The base wrapper accepts any asset, so the title falls back to UObject rather than naming UVerseAssetPtr.
				TestEqual(TEXT("Title is the accepted asset class"), Schema->GetStringField(TEXT("title")), UObject::StaticClass()->GetPathName());
			}

			// A field declared with a Verse material type is titled by the material class the picker would filter on.
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			const TSharedPtr<FJsonObject> MaterialSchema = Converter->PropertyToJsonSchema(Property);
			TestEqual(TEXT("Material field title"), MaterialSchema->GetStringField(TEXT("title")),
				verse::material::StaticClass()->GetDefaultObject<UVerseAssetPtr>()->GetAssetStaticClass()->GetPathName());
		});

		It(TEXT("defaults to null for an empty default and to a reference otherwise"), [this]()
		{
			const TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> Converter = VerseConverterFor(AssetRefName);
			if (!Converter.IsValid())
			{
				return;
			}
			FProperty* Property = FieldProperty(AssetRefName);
			for (const FString& Empty : { FString(), FString(TEXT("None")), FString(TEXT("null")) })
			{
				const TSharedPtr<FJsonValue> Default = Converter->PropertyToDefault(Property, Empty);
				TestTrue(*FString::Printf(TEXT("'%s' defaults to null"), *Empty), Default.IsValid() && Default->Type == EJson::Null);
			}
			const TSharedPtr<FJsonValue> Default = Converter->PropertyToDefault(Property, MaterialPath);
			const TSharedPtr<FJsonObject>* Reference = nullptr;
			TestTrue(TEXT("A path defaults to a reference"),
				Default.IsValid() && Default->TryGetObject(Reference) && (*Reference)->GetStringField(TEXT("refPath")) == MaterialPath);
		});
	});

	Describe(TEXT("Binding a plain field"), [this]()
	{
		It(TEXT("binds an asset by path and keeps the wrapper's paths in step"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(MaterialPath)));
			ExpectNoException();

			UVerseAssetPtr* Wrapper = Store->AssetRef;
			if (!TestNotNull(TEXT("A wrapper was created"), Wrapper))
			{
				return;
			}
			TestTrue(TEXT("Wrapper is owned by the store"), Wrapper->IsIn(Store));
			// GetAssetPath reads ResolvedAssetPath, which only the setter derives from AssetForEditor.
			TestEqual(TEXT("Wrapper's asset path"), Wrapper->GetAssetPath().ToString(), MaterialPath);
			TestEqual(TEXT("Wrapper's editor-facing path"), Wrapper->AssetForEditor.ToString(), MaterialPath);
			TestEqual(TEXT("Reads back as the asset path, not the wrapper"), ReadRefPath(Store, AssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("binds a bare string path like a refPath object"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, FString::Printf(TEXT("\"%s\""), *MaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Wrapper owned by the store"), Store->AssetRef && Store->AssetRef->IsIn(Store));
			TestEqual(TEXT("Read-back path"), ReadRefPath(Store, AssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("binds each asset with a fresh wrapper, as the picker does"), [this]()
		{
			// Repointing the old wrapper would keep the previous asset's Verse class.
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			WriteField(Store, AssetRefName, RefValue(MaterialPath));
			ExpectNoException();
			const UVerseAssetPtr* FirstWrapper = Store->AssetRef;

			TestTrue(TEXT("Second write succeeded"), WriteField(Store, AssetRefName, RefValue(OtherMaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("A new wrapper replaces the previous one"), Store->AssetRef && Store->AssetRef != FirstWrapper);
			TestTrue(TEXT("New wrapper is owned by the store"), Store->AssetRef && Store->AssetRef->IsIn(Store));
			TestEqual(TEXT("Read-back path is the second asset's"), ReadRefPath(Store, AssetRefName).Get(FString()), OtherMaterialPath);
		});

		It(TEXT("keeps the wrapper when the same asset is written again"), [this]()
		{
			// A read then write-back round trip must not reset the wrapper's edited parameters.
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			WriteField(Store, AssetRefName, RefValue(MaterialPath));
			ExpectNoException();
			const UVerseAssetPtr* FirstWrapper = Store->AssetRef;

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(MaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Same wrapper instance is kept"), FirstWrapper && Store->AssetRef == FirstWrapper);
		});

		It(TEXT("rejects a different asset for an abstract field but keeps the current asset on write-back"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UObject* Sound = FSoftObjectPath(SoundPath).TryLoad();
			UObject* OtherSound = FSoftObjectPath(OtherSoundPath).TryLoad();
			if (!TestNotNull(TEXT("First sound exists"), Sound) || !TestNotNull(TEXT("Second sound exists"), OtherSound))
			{
				return;
			}

			UClass* AbstractClass = verse::client_asset::StaticClass();
			TestTrue(TEXT("Declared class is abstract"), AbstractClass->HasAnyClassFlags(CLASS_Abstract));
			// client_asset names no native type, so the lookup yields nothing or the abstract base. Either way the
			// write falls back to the declared class and has to take the existing wrapper's.
			const UClass* FoundForSound = UE::VerseAssetsEditor::FindVerseAssetClass(FAssetData(Sound), AbstractClass);
			const UClass* FoundForOther = UE::VerseAssetsEditor::FindVerseAssetClass(FAssetData(OtherSound), AbstractClass);
			TestTrue(TEXT("Current asset has no concrete class in the lookup"), !FoundForSound || FoundForSound == AbstractClass);
			TestTrue(TEXT("Other asset has no concrete class in the lookup"), !FoundForOther || FoundForOther == AbstractClass);

			UVerseAssetReferenceTestObject* Store = NewStore();
			UVerseAssetPtr* Wrapper = NewObject<verse::sound>(Store);
			Wrapper->SetFromAsset(FAssetData(Sound));
			Store->AssetRef = Wrapper;
			TestTrue(TEXT("Both assets pass the existing wrapper's native type check"),
				Sound->IsA(Wrapper->GetAssetStaticClass()) && OtherSound->IsA(Wrapper->GetAssetStaticClass()));

			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, AbstractClass);

			TestFalse(TEXT("Changing the asset is rejected"),
				WriteRefused(Store, AssetRefName, RefValue(OtherSoundPath), TEXT("assign a value for this asset in Verse first")));
			TestTrue(TEXT("Rejection keeps the existing wrapper"), Store->AssetRef == Wrapper);
			TestEqual(TEXT("Rejection keeps the editor asset path"), Wrapper->AssetForEditor.ToString(), SoundPath);
			TestEqual(TEXT("Rejection keeps the runtime asset path"), Wrapper->GetAssetPath().ToString(), SoundPath);

			TestTrue(TEXT("Writing back the current asset succeeds"), WriteField(Store, AssetRefName, RefValue(SoundPath)));
			ExpectNoException();
			TestTrue(TEXT("Write-back preserves the existing instance"), Store->AssetRef == Wrapper);
		});

		It(TEXT("rejects an asset the field's declared type does not accept"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());

			TestFalse(TEXT("Texture rejected for a material field"), WriteRefused(Store, AssetRefName, RefValue(TexturePath), TEXT("takes a")));
			TestNull(TEXT("No wrapper assigned"), Store->AssetRef.Get());
			TestEqual(TEXT("No wrapper left behind"), CountWrappersOwnedBy(Store), 0);

			TestTrue(TEXT("Material accepted"), WriteField(Store, AssetRefName, RefValue(MaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Wrapper is of the declared class"), Store->AssetRef && Store->AssetRef->GetClass() == verse::material::StaticClass());
		});

		It(TEXT("binds a wrapper of its own instead of reusing one the store does not own"), [this]()
		{
			// Repointing a shared wrapper would move every field that references it.
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			UVerseAssetPtr* Shared = NewSharedWrapper(MaterialPath);
			Store->AssetRef = Shared;

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(MaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("A new wrapper owned by the store"), Store->AssetRef && Store->AssetRef != Shared && Store->AssetRef->IsIn(Store));
			TestEqual(TEXT("Shared wrapper untouched"), Shared->AssetForEditor.ToString(), MaterialPath);
			TestEqual(TEXT("Read-back path"), ReadRefPath(Store, AssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("builds a texture wrapper with its dimensions, as the picker does"), [this]()
		{
			// The native fixture cannot declare a texture-typed field, so this drives the wrapper factory the bind
			// path uses. FAssetData gathers the Dimensions tag from the loaded texture itself.
			UObject* Texture = FSoftObjectPath(TexturePath).TryLoad();
			if (!TestNotNull(TEXT("Texture exists"), Texture))
			{
				return;
			}
			const verse::texture* Wrapper = Cast<verse::texture>(
				UE::VerseAssetsEditor::NewVerseAsset(NewStore(), verse::texture::StaticClass(), FAssetData(Texture)));
			if (!TestNotNull(TEXT("Wrapper is a texture"), Wrapper))
			{
				return;
			}
			TestTrue(TEXT("Width is set"), Wrapper->Width.Get() > 0.0);
			TestTrue(TEXT("Height is set"), Wrapper->Height.Get() > 0.0);
		});
	});

	Describe(TEXT("Clearing a plain field"), [this]()
	{
		It(TEXT("clears the reference on null, on a null refPath and on an empty one"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			for (const FString& ClearValue : ClearValues())
			{
				UVerseAssetReferenceTestObject* Store = NewStore();
				WriteField(Store, AssetRefName, RefValue(MaterialPath));
				ExpectNoException();

				TestTrue(*FString::Printf(TEXT("Clear with '%s' succeeded"), *ClearValue), WriteField(Store, AssetRefName, ClearValue));
				ExpectNoException();
				// A wrapper is the only value a plain field can hold, so clearing leaves an unbound one rather than null.
				UVerseAssetPtr* Cleared = Store->AssetRef;
				if (!TestNotNull(TEXT("Clearing left a wrapper in place"), Cleared))
				{
					continue;
				}
				// Both paths, since clearing only ResolvedAssetPath resolves the asset back off AssetForEditor.
				TestTrue(TEXT("Wrapper's asset path is empty"), Cleared->GetAssetPath().IsNone());
				TestTrue(TEXT("Wrapper's editor-facing path is empty"), Cleared->AssetForEditor.IsNull());
				TestFalse(TEXT("Cleared reference reads back as unset"), ReadRefPath(Store, AssetRefName).IsSet());
				TestTrue(TEXT("Cleared reference is still reported"), ReportsField(Store, AssetRefName));
			}
		});

		It(TEXT("treats None and null paths as a clear"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			for (const FString& ClearValue : { RefValue(TEXT("None")), RefValue(TEXT("null")), FString(TEXT("\"None\"")) })
			{
				UVerseAssetReferenceTestObject* Store = NewStore();
				WriteField(Store, AssetRefName, RefValue(MaterialPath));
				ExpectNoException();

				TestTrue(*FString::Printf(TEXT("Clear with %s succeeded"), *ClearValue), WriteField(Store, AssetRefName, ClearValue));
				ExpectNoException();
				TestTrue(TEXT("Wrapper stays, unbound"), Store->AssetRef && Store->AssetRef->AssetForEditor.IsNull());
				TestFalse(TEXT("Reads back as unset"), ReadRefPath(Store, AssetRefName).IsSet());
			}
		});

		It(TEXT("clears a field that is already clear"), [this]()
		{
			// Nothing to unbind is not a failure, and a second clear lands the same as the first.
			for (const FString& ClearValue : ClearValues())
			{
				UVerseAssetReferenceTestObject* Store = NewStore();
				TestTrue(*FString::Printf(TEXT("Clear with '%s' on an unset field succeeded"), *ClearValue), WriteField(Store, AssetRefName, ClearValue));
				ExpectNoException();
				TestFalse(TEXT("Field reads back as unset"), ReadRefPath(Store, AssetRefName).IsSet());

				TestTrue(*FString::Printf(TEXT("Second clear with '%s' succeeded"), *ClearValue), WriteField(Store, AssetRefName, ClearValue));
				ExpectNoException();
				TestFalse(TEXT("Field still reads back as unset"), ReadRefPath(Store, AssetRefName).IsSet());
			}
		});

		It(TEXT("clears a field holding a wrapper it does not own by installing an unbound one of its own"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			UVerseAssetPtr* Shared = NewSharedWrapper(MaterialPath);
			Store->AssetRef = Shared;

			TestTrue(TEXT("Clear succeeded"), WriteField(Store, AssetRefName, TEXT("null")));
			ExpectNoException();
			TestTrue(TEXT("A new unbound wrapper owned by the store"),
				Store->AssetRef && Store->AssetRef != Shared && Store->AssetRef->IsIn(Store) && Store->AssetRef->AssetForEditor.IsNull());
			TestEqual(TEXT("Shared wrapper untouched"), Shared->AssetForEditor.ToString(), MaterialPath);
		});
	});

	Describe(TEXT("Optional fields"), [this]()
	{
		It(TEXT("binds an optional reference, which starts out unset"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			TestFalse(TEXT("Unset optional reads back as absent"), ReadRefPath(Store, OptionalAssetRefName).IsSet());

			TestTrue(TEXT("Write succeeded"), WriteField(Store, OptionalAssetRefName, RefValue(MaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Optional is now set"), Store->OptionalAssetRef.IsSet());
			TestEqual(TEXT("Read-back path is the asset's"), ReadRefPath(Store, OptionalAssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("clears an optional reference back to unset, not to an unbound wrapper"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			for (const FString& ClearValue : ClearValues())
			{
				UVerseAssetReferenceTestObject* Store = NewStore();
				WriteField(Store, OptionalAssetRefName, RefValue(MaterialPath));
				ExpectNoException();

				TestTrue(*FString::Printf(TEXT("Clear with '%s' succeeded"), *ClearValue), WriteField(Store, OptionalAssetRefName, ClearValue));
				ExpectNoException();
				// An optional has an empty state of its own, unlike a plain field.
				TestFalse(TEXT("Optional is unset"), Store->OptionalAssetRef.IsSet());
				TestFalse(TEXT("Cleared reference reads back as unset"), ReadRefPath(Store, OptionalAssetRefName).IsSet());
			}
		});

		It(TEXT("leaves an unset optional unset when the bind is rejected"), [this]()
		{
			// The option is marked set only once the asset is accepted, so a refused write cannot half-fill it.
			UVerseAssetReferenceTestObject* Store = NewStore();
			TestFalse(TEXT("Write rejected"),
				WriteRefused(Store, OptionalAssetRefName, RefValue(FSoftObjectPath(GetMutableDefault<AActor>()).ToString()), TEXT("is a placed actor")));
			TestFalse(TEXT("Optional is still unset"), Store->OptionalAssetRef.IsSet());
		});
	});

	Describe(TEXT("Refused writes"), [this]()
	{
		It(TEXT("rejects an object without a refPath, leaving the slot alone"), [this]()
		{
			// {} is how an agent says "no change", so it must never read as a clear.
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			WriteField(Store, AssetRefName, RefValue(MaterialPath));
			ExpectNoException();
			const UVerseAssetPtr* Bound = Store->AssetRef;

			TestFalse(TEXT("Write rejected"), WriteRefused(Store, AssetRefName, TEXT("{}"), TEXT("takes {\"refPath\"")));
			TestTrue(TEXT("Wrapper untouched"), Store->AssetRef == Bound);
			TestEqual(TEXT("Read-back path"), ReadRefPath(Store, AssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("rejects a refPath that is not a string, leaving the slot alone"), [this]()
		{
			// A number in refPath is a malformed write, not the empty path a clear would read as.
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			WriteField(Store, AssetRefName, RefValue(MaterialPath));
			ExpectNoException();
			const UVerseAssetPtr* Bound = Store->AssetRef;

			TestFalse(TEXT("Write rejected"), WriteRefused(Store, AssetRefName, TEXT("{\"refPath\": 5}"), TEXT("takes {\"refPath\"")));
			TestTrue(TEXT("Wrapper untouched"), Store->AssetRef == Bound);
			TestEqual(TEXT("Read-back path"), ReadRefPath(Store, AssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("rejects a value that is not a reference, leaving the field alone"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			WriteField(Store, AssetRefName, RefValue(MaterialPath));
			ExpectNoException();

			TestFalse(TEXT("Write rejected"), WriteRefused(Store, AssetRefName, TEXT("5"), TEXT("takes {\"refPath\"")));
			TestEqual(TEXT("Reference is unchanged"), ReadRefPath(Store, AssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("names the asset class the field accepts in the expected shape of a refused write"), [this]()
		{
			// The field's default serializes as null, so the shape comes from the converter's schema rather than from a default value.
			UVerseAssetReferenceTestObject* Store = NewStore();
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			const FString AcceptedClass = verse::material::StaticClass()->GetDefaultObject<UVerseAssetPtr>()->GetAssetStaticClass()->GetName();
			TestFalse(TEXT("Write rejected"), WriteRefused(Store, AssetRefName, TEXT("5"), TEXT("takes {\"refPath\"")));
			TestTrue(TEXT("Expected shape names the accepted class"),
				LastRefusal.Contains(FString::Printf(TEXT("expected shape: {\"refPath\":\"<object path of existing %s>\"}"), *AcceptedClass)));
		});

		It(TEXT("shows a placeholder element in the expected shape of a refused array of references"), [this]()
		{
			UVerseAssetReferenceTestObject* Store = NewStore();
			TestFalse(TEXT("Write rejected"), WriteRefused(Store, AssetRefsName, TEXT("[5]"), TEXT("takes {\"refPath\"")));
			TestTrue(TEXT("Expected shape holds a placeholder element"),
				LastRefusal.Contains(TEXT("expected shape: [{\"refPath\":\"<object path of existing Object>\"}]")));
			TestEqual(TEXT("No element written"), Store->AssetRefs.Num(), 0);
		});

		It(TEXT("refuses a wrapper's own path and does not mistake it for the referenced asset"), [this]()
		{
			// A wrapper belongs to one field. No read ever returns its path.
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			WriteField(Store, AssetRefName, RefValue(MaterialPath));
			ExpectNoException();
			if (!TestNotNull(TEXT("A wrapper was created"), Store->AssetRef.Get()))
			{
				return;
			}

			TestFalse(TEXT("Wrapper path rejected"),
				WriteRefused(Store, AssetRefName, RefValue(Store->AssetRef->GetPathName()), TEXT("not something it can point at")));
			TestEqual(TEXT("Asset is unchanged, not overwritten with the wrapper path"), ReadRefPath(Store, AssetRefName).Get(FString()), MaterialPath);
		});

		It(TEXT("rejects a refPath that resolves to nothing"), [this]()
		{
			UVerseAssetReferenceTestObject* Store = NewStore();
			// Loading a missing path logs the engine's own not-found warning before the converter refuses.
			AddExpectedMessagePlain(TEXT("Failed to find object"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			TestFalse(TEXT("Write rejected"), WriteRefused(Store, AssetRefName, RefValue(TEXT("/Engine/NoSuch.NoSuch")), TEXT("Nothing found at")));
			TestNull(TEXT("Rejection left no wrapper behind"), Store->AssetRef.Get());
		});

		It(TEXT("rejects an actor for an asset reference"), [this]()
		{
			UVerseAssetReferenceTestObject* Store = NewStore();
			TestFalse(TEXT("Write rejected"),
				WriteRefused(Store, AssetRefName, RefValue(FSoftObjectPath(GetMutableDefault<AActor>()).ToString()), TEXT("is a placed actor")));
			TestNull(TEXT("Rejection left no wrapper behind"), Store->AssetRef.Get());
		});

		It(TEXT("refuses an asset the project's reference filter rejects, leaving no wrapper behind"), [this]()
		{
			FScopedAssetReferenceFilter RefuseEverything(false);
			UVerseAssetReferenceTestObject* Store = NewStore();

			TestFalse(TEXT("Write rejected"), WriteRefused(Store, AssetRefName, RefValue(MaterialPath), TEXT("can't be referenced from")));
			TestNull(TEXT("No wrapper assigned"), Store->AssetRef.Get());
			TestEqual(TEXT("No wrapper left behind"), CountWrappersOwnedBy(Store), 0);
		});

		It(TEXT("rejects a write with no owning object to hold the wrapper"), [this]()
		{
			const TSharedPtr<UE::ToolsetRegistry::FToolsetJsonConverter> Converter = VerseConverterFor(AssetRefName);
			if (!Converter.IsValid())
			{
				return;
			}
			UVerseAssetReferenceTestObject* Store = NewStore();
			FProperty* Property = FieldProperty(AssetRefName);
			const TSharedPtr<FJsonValue> Json = ParseJsonValue(RefValue(MaterialPath));
			UE::ToolsetRegistry::FToolsetJsonImportContext Context;

			bool bConverted = true;
			AddExpectedMessagePlain(TEXT("owning object"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			ExceptionHandler->CaptureErrorsIn([&bConverted, &Converter, &Json, Property, Store, &Context]()
			{
				bConverted = Converter->JsonDataToProperty(Json, Property, Property->ContainerPtrToValuePtr<void>(Store), Context);
			});
			TestFalse(TEXT("Conversion rejected"), bConverted);
			ExpectExceptionContains(TEXT("owning object"));
			TestNull(TEXT("No wrapper assigned"), Store->AssetRef.Get());
		});
	});

	Describe(TEXT("Material parameters"), [this]()
	{
		AfterEach([this]()
		{
			for (UClass* TestClass : ReflectedMaterialClasses)
			{
				RetireReflectedMaterialClass(TestClass);
			}
			ReflectedMaterialClasses.Reset();
		});

		It(TEXT("chooses the unreflected class unless parameters carry over"), [this]()
		{
			UClass* MaterialClass = verse::material::StaticClass();
			UClass* CurrentClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName });
			UClass* SharingClass = NewReflectedMaterialClass(OtherMaterialPath, { RoughnessName, OtherParamName });
			const TArray<TObjectKey<UClass>> BaseClasses = { MaterialClass };
			const FAssetData OtherMaterial(FSoftObjectPath(OtherMaterialPath).TryLoad());

			bool bCopyMatchingParams = true;
			TestTrue(TEXT("No current class: the base class"),
				UE::VerseAssetsEditor::ChooseWrapperClassForAssignment(nullptr, BaseClasses, OtherMaterial, bCopyMatchingParams) == MaterialClass);
			TestFalse(TEXT("No current class: nothing to copy"), bCopyMatchingParams);

			TestTrue(TEXT("Current class without params: the base class"),
				UE::VerseAssetsEditor::ChooseWrapperClassForAssignment(MaterialClass, BaseClasses, OtherMaterial, bCopyMatchingParams) == MaterialClass);
			TestFalse(TEXT("Current class without params: nothing to copy"), bCopyMatchingParams);

			TestTrue(TEXT("Shared params: the incoming asset's reflected class"),
				UE::VerseAssetsEditor::ChooseWrapperClassForAssignment(CurrentClass, BaseClasses, OtherMaterial, bCopyMatchingParams) == SharingClass);
			TestTrue(TEXT("Shared params: copy them"), bCopyMatchingParams);

			const FAssetData Texture(FSoftObjectPath(TexturePath).TryLoad());
			TestNull(TEXT("An asset the property can't hold: nothing"),
				UE::VerseAssetsEditor::ChooseWrapperClassForAssignment(CurrentClass, BaseClasses, Texture, bCopyMatchingParams));
			TestFalse(TEXT("An asset the property can't hold: nothing to copy"), bCopyMatchingParams);
		});

		It(TEXT("doesn't opt a field into the asset's reflected class when binding it"), [this]()
		{
			// A reflected class forces a MID per slot, so it's left to the Enable Parameters button.
			FScopedAssetReferenceFilter AllowEverything(true);
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			NewReflectedMaterialClass(MaterialPath, { RoughnessName });

			UVerseAssetReferenceTestObject* Store = NewStore();
			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(MaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Wrapper is of the base class"), Store->AssetRef && Store->AssetRef->GetClass() == verse::material::StaticClass());
		});

		It(TEXT("keeps an enabled reflected class, and its values, when the same asset is written back"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			UClass* ReflectedClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName });

			UVerseAssetReferenceTestObject* Store = NewStore();
			UVerseAssetPtr* Wrapper = NewParamWrapper(Store, ReflectedClass, MaterialPath);
			SetFloatParam(Wrapper, RoughnessName, 0.25f);
			Store->AssetRef = Wrapper;

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(MaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Same wrapper instance is kept"), Store->AssetRef == Wrapper);
			TestTrue(TEXT("Reflected class is kept"), Store->AssetRef && Store->AssetRef->GetClass() == ReflectedClass);
			TestEqual(TEXT("Parameter value is kept"), GetFloatParam(Store->AssetRef, RoughnessName), 0.25f);
		});

		It(TEXT("gives a wrapper of its own the reflected class and values of one the store does not own"), [this]()
		{
			// The shape a prefab instance takes when writing back the asset its template's wrapper holds.
			FScopedAssetReferenceFilter AllowEverything(true);
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			UClass* ReflectedClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName }, { TintAmountName() });

			UVerseAssetPtr* Shared = NewParamWrapper(GetTransientPackage(), ReflectedClass, MaterialPath);
			SetFloatParam(Shared, RoughnessName, 0.25f);
			SetFloatParam(Shared, TintAmountName(), 0.5f);
			UVerseAssetReferenceTestObject* Store = NewStore();
			Store->AssetRef = Shared;

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(MaterialPath)));
			ExpectNoException();
			UVerseAssetPtr* Wrapper = Store->AssetRef;
			TestTrue(TEXT("A new wrapper owned by the store"), Wrapper && Wrapper != Shared && Wrapper->IsIn(Store));
			TestTrue(TEXT("Reflected class is kept"), Wrapper && Wrapper->GetClass() == ReflectedClass);
			TestEqual(TEXT("Plain parameter value is copied"), GetFloatParam(Wrapper, RoughnessName), 0.25f);
			TestEqual(TEXT("Accessor parameter value is copied"), GetFloatParam(Wrapper, TintAmountName()), 0.5f);
		});

		It(TEXT("keeps parameters enabled when swapping to an asset that shares some, carrying their values over"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			UClass* CurrentClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName }, { TintAmountName() });
			UClass* SharingClass = NewReflectedMaterialClass(OtherMaterialPath, { RoughnessName, OtherParamName }, { TintAmountName() });

			UVerseAssetReferenceTestObject* Store = NewStore();
			UVerseAssetPtr* Previous = NewParamWrapper(Store, CurrentClass, MaterialPath);
			SetFloatParam(Previous, RoughnessName, 0.25f);
			SetFloatParam(Previous, TintAmountName(), 0.5f);
			Store->AssetRef = Previous;

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(OtherMaterialPath)));
			ExpectNoException();
			UVerseAssetPtr* Wrapper = Store->AssetRef;
			TestTrue(TEXT("Wrapper is of the incoming asset's reflected class"), Wrapper && Wrapper->GetClass() == SharingClass);
			TestEqual(TEXT("Wrapper is bound to the incoming asset"), Wrapper ? Wrapper->AssetForEditor.ToString() : FString(), OtherMaterialPath);
			TestEqual(TEXT("Shared plain parameter is carried over"), GetFloatParam(Wrapper, RoughnessName), 0.25f);
			TestEqual(TEXT("Shared accessor parameter is carried over"), GetFloatParam(Wrapper, TintAmountName()), 0.5f);
			TestEqual(TEXT("Parameter only the incoming class has is at its default"), GetFloatParam(Wrapper, OtherParamName), 0.0f);
		});

		It(TEXT("drops back to the base class when swapping to an asset that shares no parameters"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			UClass* CurrentClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName });
			NewReflectedMaterialClass(OtherMaterialPath, { UnrelatedParamName });

			UVerseAssetReferenceTestObject* Store = NewStore();
			Store->AssetRef = NewParamWrapper(Store, CurrentClass, MaterialPath);

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(OtherMaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Wrapper is of the base class"), Store->AssetRef && Store->AssetRef->GetClass() == verse::material::StaticClass());
		});

		It(TEXT("writes a slot parameter to the wrapper the owner holds"), [this]()
		{
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			UClass* ReflectedClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName });

			UVerseAssetReferenceTestObject* Store = NewStore();
			UVerseAssetPtr* Wrapper = NewParamWrapper(Store, ReflectedClass, MaterialPath);
			Store->AssetRef = Wrapper;

			UE::VerseAssetsEditor::FVerseAssetSlot Slot;
			if (!TestTrue(TEXT("Slot found"), UE::VerseAssetsEditor::FindVerseAssetSlot(Store, AssetRefName, Slot)))
			{
				return;
			}
			TestTrue(TEXT("Write succeeded"), UE::VerseAssetsEditor::SetParamValueFromText(Slot, RoughnessName, TEXT("0.75")));
			TestTrue(TEXT("Same wrapper instance is kept"), Store->AssetRef == Wrapper);
			TestEqual(TEXT("Parameter written"), GetFloatParam(Wrapper, RoughnessName), 0.75f);
		});

		It(TEXT("gives a slot a wrapper of its own before writing a parameter of one it does not own"), [this]()
		{
			// Writing through to a prefab template's wrapper would change the parameter for every instance sharing it.
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			UClass* ReflectedClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName }, { TintAmountName() });

			UVerseAssetPtr* Shared = NewParamWrapper(GetTransientPackage(), ReflectedClass, MaterialPath);
			SetFloatParam(Shared, RoughnessName, 0.25f);
			SetFloatParam(Shared, TintAmountName(), 0.5f);
			UVerseAssetReferenceTestObject* Store = NewStore();
			Store->AssetRef = Shared;

			UE::VerseAssetsEditor::FVerseAssetSlot Slot;
			if (!TestTrue(TEXT("Slot found"), UE::VerseAssetsEditor::FindVerseAssetSlot(Store, AssetRefName, Slot)))
			{
				return;
			}
			TestTrue(TEXT("Write succeeded"), UE::VerseAssetsEditor::SetParamValueFromText(Slot, RoughnessName, TEXT("0.75")));
			TestEqual(TEXT("Shared wrapper untouched"), GetFloatParam(Shared, RoughnessName), 0.25f);

			UVerseAssetPtr* Wrapper = Store->AssetRef;
			TestTrue(TEXT("A new wrapper owned by the store"), Wrapper && Wrapper != Shared && Wrapper->IsIn(Store));
			TestTrue(TEXT("Reflected class is kept"), Wrapper && Wrapper->GetClass() == ReflectedClass);
			TestEqual(TEXT("Wrapper is bound to the same asset"), Wrapper ? Wrapper->AssetForEditor.ToString() : FString(), MaterialPath);
			TestEqual(TEXT("Parameter written to the new wrapper"), GetFloatParam(Wrapper, RoughnessName), 0.75f);
			TestEqual(TEXT("Other parameter values carried over"), GetFloatParam(Wrapper, TintAmountName()), 0.5f);
		});

		It(TEXT("changes nothing when a slot parameter's text doesn't import"), [this]()
		{
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			UClass* ReflectedClass = NewReflectedMaterialClass(MaterialPath, { RoughnessName });

			UVerseAssetPtr* Shared = NewParamWrapper(GetTransientPackage(), ReflectedClass, MaterialPath);
			SetFloatParam(Shared, RoughnessName, 0.25f);
			UVerseAssetReferenceTestObject* Store = NewStore();
			Store->AssetRef = Shared;

			UE::VerseAssetsEditor::FVerseAssetSlot Slot;
			if (!TestTrue(TEXT("Slot found"), UE::VerseAssetsEditor::FindVerseAssetSlot(Store, AssetRefName, Slot)))
			{
				return;
			}
			TestFalse(TEXT("Non-numeric text refused"), UE::VerseAssetsEditor::SetParamValueFromText(Slot, RoughnessName, TEXT("not a number")));
			TestFalse(TEXT("Number with trailing text refused"), UE::VerseAssetsEditor::SetParamValueFromText(Slot, RoughnessName, TEXT("0.5abc")));
			TestTrue(TEXT("Shared wrapper not replaced"), Store->AssetRef == Shared);
			TestEqual(TEXT("Parameter unchanged"), GetFloatParam(Shared, RoughnessName), 0.25f);
		});

		It(TEXT("stays on the base class when swapping from a field without parameters enabled"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			FObjectProperty* Property = CastFieldChecked<FObjectProperty>(FieldProperty(AssetRefName));
			TGuardValue<TObjectPtr<UClass>> DeclaredClassGuard(Property->PropertyClass, verse::material::StaticClass());
			NewReflectedMaterialClass(MaterialPath, { RoughnessName });
			NewReflectedMaterialClass(OtherMaterialPath, { RoughnessName });

			UVerseAssetReferenceTestObject* Store = NewStore();
			WriteField(Store, AssetRefName, RefValue(MaterialPath));
			ExpectNoException();

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefName, RefValue(OtherMaterialPath)));
			ExpectNoException();
			TestTrue(TEXT("Wrapper is of the base class"), Store->AssetRef && Store->AssetRef->GetClass() == verse::material::StaticClass());
		});
	});

	Describe(TEXT("Arrays"), [this]()
	{
		It(TEXT("binds each element of an array of references under the store"), [this]()
		{
			FScopedAssetReferenceFilter AllowEverything(true);
			UVerseAssetReferenceTestObject* Store = NewStore();
			const FString Elements = FString::Printf(TEXT("[%s, %s]"), *RefValue(MaterialPath), *RefValue(OtherMaterialPath));

			TestTrue(TEXT("Write succeeded"), WriteField(Store, AssetRefsName, Elements));
			ExpectNoException();
			if (!TestEqual(TEXT("Two elements"), Store->AssetRefs.Num(), 2))
			{
				return;
			}
			TestTrue(TEXT("First element owned and bound"), Store->AssetRefs[0] && Store->AssetRefs[0]->IsIn(Store) && Store->AssetRefs[0]->AssetForEditor.ToString() == MaterialPath);
			TestTrue(TEXT("Second element owned and bound"), Store->AssetRefs[1] && Store->AssetRefs[1]->IsIn(Store) && Store->AssetRefs[1]->AssetForEditor.ToString() == OtherMaterialPath);

			const TSharedPtr<FJsonObject> Parsed = Read(Store, AssetRefsName);
			const TArray<TSharedPtr<FJsonValue>>* ReadBack = nullptr;
			if (!TestTrue(TEXT("Reads back as an array"), Parsed.IsValid() && Parsed->TryGetArrayField(AssetRefsName.ToString(), ReadBack)) || !ReadBack)
			{
				return;
			}
			if (!TestEqual(TEXT("Two elements read back"), ReadBack->Num(), 2))
			{
				return;
			}
			const TSharedPtr<FJsonObject>* First = nullptr;
			TestTrue(TEXT("Elements read back as asset paths"), (*ReadBack)[0]->TryGetObject(First) && (*First)->GetStringField(TEXT("refPath")) == MaterialPath);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
