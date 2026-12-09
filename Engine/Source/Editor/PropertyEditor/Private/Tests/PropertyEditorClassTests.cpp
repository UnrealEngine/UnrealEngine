// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyEditorClassTests.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Engine/Texture2D.h"
#include "Factories/TedsPropertyNodeFactory.h"
#include "ISinglePropertyView.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorHelpers.h"
#include "PropertyEditorModule.h"
#include "PropertyEditorUtils.h"
#include "PropertyHandle.h"
#include "PropertyHandleImpl.h"
#include "PropertyNode.h"
#include "UObject/Package.h"
#include "UObject/PropertyOptional.h"
#include "UObject/VerseClassProperty.h"
#include "UserInterface/PropertyEditor/SPropertyEditorClass.h"
#include "VerseVM/VVMVerseClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PropertyEditorClassTests)

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::PropertyEditor::Private::ClassTests
{
	class FAllowAllClassViewerFilter : public IClassViewerFilter
	{
	public:
		virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			return true;
		}

		virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			return true;
		}
	};

	// Editors can register a global class viewer filter (UEFN's only allows listed classes), which would reject these test classes.
	class FScopedAllowAllGlobalClassViewerFilter
	{
	public:
		FScopedAllowAllGlobalClassViewerFilter()
			: ClassViewerModule(FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer"))
			, PreviousFilter(ClassViewerModule.GetGlobalClassViewerFilter())
		{
			ClassViewerModule.RegisterGlobalClassViewerFilter(MakeShared<FAllowAllClassViewerFilter>());
		}

		~FScopedAllowAllGlobalClassViewerFilter()
		{
			ClassViewerModule.RegisterGlobalClassViewerFilter(PreviousFilter.IsValid() ? PreviousFilter.ToSharedRef() : MakeShared<FAllowAllClassViewerFilter>());
		}

	private:
		FClassViewerModule& ClassViewerModule;
		TSharedPtr<IClassViewerFilter> PreviousFilter;
	};

	TSharedRef<SPropertyEditorClass> MakeClassPicker(bool bAllowAbstract)
	{
		return SNew(SPropertyEditorClass)
			.MetaClass(UObject::StaticClass())
			.RequiredInterface(UPropertyEditorClassTestInterface::StaticClass())
			.AllowAbstract(bAllowAbstract)
			.ShowViewOptions(false)
			.ShowTree(false)
			.SelectedClass(static_cast<const UClass*>(nullptr))
			.OnSetClass(FOnSetClass::CreateLambda([](const UClass*) {}));
	}

	bool ContainsWidgetOfType(const TSharedRef<SWidget>& Widget, FName Type)
	{
		if (Widget->GetType() == Type)
		{
			return true;
		}

		FChildren* const Children = Widget->GetChildren();
		for (int32 ChildIndex = 0; Children && ChildIndex < Children->Num(); ++ChildIndex)
		{
			if (ContainsWidgetOfType(Children->GetChildAt(ChildIndex), Type))
			{
				return true;
			}
		}
		return false;
	}

	struct FTestPropertyHandle
	{
		// The handle's property node is owned by the view, so the view must outlive every use of the handle.
		TSharedPtr<ISinglePropertyView> View;
		TSharedPtr<IPropertyHandle> Handle;
	};

	FTestPropertyHandle MakePropertyHandle(UPropertyEditorClassTestOwner* Owner, FName PropertyName)
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		FTestPropertyHandle Result;
		Result.View = PropertyEditorModule.CreateSingleProperty(Owner, PropertyName, FSinglePropertyParams{});
		Result.Handle = Result.View.IsValid() ? Result.View->GetPropertyHandle() : nullptr;
		return Result;
	}

	bool ContainsPossibleValue(IPropertyHandle& PropertyHandle, const UClass* Class)
	{
		TArray<FPropertyPossibleValue> PossibleValues;
		PropertyHandle.GeneratePossibleValues(PossibleValues);
		return PossibleValues.ContainsByPredicate([Class](const FPropertyPossibleValue& PossibleValue)
		{
			return PossibleValue.Value == Class->GetName();
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPropertyEditorTests_ClassPickerRequiredInterface, "PropertyEditor.ClassPicker.RequiredInterface", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPropertyEditorTests_ClassPickerRequiredInterface::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Private::ClassTests;

	const FScopedAllowAllGlobalClassViewerFilter AllowAllGlobalFilter;

	const UClass* const Interface = UPropertyEditorClassTestInterface::StaticClass();
	const UClass* const DerivedInterface = UPropertyEditorClassTestDerivedInterface::StaticClass();
	const UClass* const SiblingInterface = UPropertyEditorClassTestSiblingInterface::StaticClass();
	const UClass* const Implementer = UPropertyEditorClassTestImplementer::StaticClass();
	const UClass* const Unrelated = UPropertyEditorClassTestUnrelated::StaticClass();

	{
		const TSharedRef<SPropertyEditorClass> Picker = MakeClassPicker(true);
		TestTrue(TEXT("AllowAbstract: the required interface itself is allowed"), Picker->IsClassAllowed(Interface));
		TestTrue(TEXT("AllowAbstract: an interface deriving from the required interface is allowed"), Picker->IsClassAllowed(DerivedInterface));
		TestTrue(TEXT("AllowAbstract: an implementing class is allowed"), Picker->IsClassAllowed(Implementer));
		TestFalse(TEXT("AllowAbstract: an unrelated interface is rejected"), Picker->IsClassAllowed(SiblingInterface));
		TestFalse(TEXT("AllowAbstract: an unrelated class is rejected"), Picker->IsClassAllowed(Unrelated));
		TestFalse(TEXT("AllowAbstract: UInterface is rejected"), Picker->IsClassAllowed(UInterface::StaticClass()));
	}

	{
		const TSharedRef<SPropertyEditorClass> Picker = MakeClassPicker(false);
		TestFalse(TEXT("No AllowAbstract: the required interface itself is rejected"), Picker->IsClassAllowed(Interface));
		TestFalse(TEXT("No AllowAbstract: a derived interface is rejected"), Picker->IsClassAllowed(DerivedInterface));
		TestTrue(TEXT("No AllowAbstract: an implementing class is allowed"), Picker->IsClassAllowed(Implementer));
		TestFalse(TEXT("No AllowAbstract: an unrelated class is rejected"), Picker->IsClassAllowed(Unrelated));
	}

	TestTrue(TEXT("SatisfiesRequiredInterface: no required interface accepts any class"), PropertyEditorHelpers::SatisfiesRequiredInterface(*Unrelated, nullptr, false));
	TestFalse(TEXT("SatisfiesRequiredInterface: the interface itself needs AllowAbstract"), PropertyEditorHelpers::SatisfiesRequiredInterface(*Interface, Interface, false));
	TestFalse(TEXT("SatisfiesRequiredInterface: a non-interface MustImplement matches nothing"), PropertyEditorHelpers::SatisfiesRequiredInterface(*Implementer, UObject::StaticClass(), true));
	TestFalse(TEXT("SatisfiesRequiredInterface: MustImplement UInterface does not match every interface"), PropertyEditorHelpers::SatisfiesRequiredInterface(*Interface, UInterface::StaticClass(), true));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPropertyEditorTests_ClassPropertyRequiredInterface, "PropertyEditor.ClassPicker.RequiredInterfaceProperty", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPropertyEditorTests_ClassPropertyRequiredInterface::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Private::ClassTests;

	const UClass* const Interface = UPropertyEditorClassTestInterface::StaticClass();
	const UClass* const Implementer = UPropertyEditorClassTestImplementer::StaticClass();

	UPropertyEditorClassTestOwner* const Owner = NewObject<UPropertyEditorClassTestOwner>();

	const FTestPropertyHandle ClassAllowAbstract = MakePropertyHandle(Owner, GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, ClassAllowAbstract));
	const FTestPropertyHandle ClassAllowAbstractFalse = MakePropertyHandle(Owner, GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, ClassAllowAbstractFalse));
	const FTestPropertyHandle SoftClassAllowAbstract = MakePropertyHandle(Owner, GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, SoftClassAllowAbstract));
	const FTestPropertyHandle SoftClassNoAllowAbstract = MakePropertyHandle(Owner, GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, SoftClassNoAllowAbstract));
	if (!TestTrue(TEXT("Property handles were created"), ClassAllowAbstract.Handle.IsValid() && ClassAllowAbstractFalse.Handle.IsValid() && SoftClassAllowAbstract.Handle.IsValid() && SoftClassNoAllowAbstract.Handle.IsValid()))
	{
		return false;
	}

	TestTrue(TEXT("AllowAbstract: the possible values list the required interface"), ContainsPossibleValue(*ClassAllowAbstract.Handle, Interface));
	TestTrue(TEXT("AllowAbstract: the possible values list an implementing class"), ContainsPossibleValue(*ClassAllowAbstract.Handle, Implementer));
	TestFalse(TEXT("AllowAbstract=\"false\": the possible values omit the required interface"), ContainsPossibleValue(*ClassAllowAbstractFalse.Handle, Interface));
	TestTrue(TEXT("AllowAbstract=\"false\": the possible values list an implementing class"), ContainsPossibleValue(*ClassAllowAbstractFalse.Handle, Implementer));

	TestTrue(TEXT("AllowAbstract: a soft class path accepts the required interface"), SoftClassAllowAbstract.Handle->SetValueFromFormattedString(Interface->GetPathName()) == FPropertyAccess::Success);
	TestTrue(TEXT("AllowAbstract: the soft class path stores the required interface"), Owner->SoftClassAllowAbstract == FSoftClassPath(Interface));

	TestTrue(TEXT("No AllowAbstract: a soft class path rejects the required interface"), SoftClassNoAllowAbstract.Handle->SetValueFromFormattedString(Interface->GetPathName()) == FPropertyAccess::Fail);
	TestTrue(TEXT("No AllowAbstract: the soft class path stays unset"), Owner->SoftClassNoAllowAbstract.IsNull());
	TestTrue(TEXT("No AllowAbstract: a soft class path accepts an implementing class"), SoftClassNoAllowAbstract.Handle->SetValueFromFormattedString(Implementer->GetPathName()) == FPropertyAccess::Success);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPropertyEditorTests_TedsOptionalNativeClass, "PropertyEditor.ClassPicker.TedsOptionalNativeClass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPropertyEditorTests_TedsOptionalNativeClass::RunTest(const FString& Parameters)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::PropertyEditor::Private::ClassTests;

	ICoreProvider* const Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	IUiProvider* const StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	const UTedsPropertyEditorFactory* const Factory = Storage ? Storage->FindFactory<UTedsPropertyEditorFactory>() : nullptr;
	if (!Storage || !StorageUi || !Factory)
	{
		AddInfo(TEXT("Skipped: TEDS or its property editor factory is not available."));
		return true;
	}

	UPropertyEditorClassTestOwner* const Owner = NewObject<UPropertyEditorClassTestOwner>();
	const FTestPropertyHandle OptionalClass = MakePropertyHandle(Owner, GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, OptionalClassAllowAbstract));
	if (!TestTrue(TEXT("Property handle was created"), OptionalClass.Handle.IsValid()))
	{
		return false;
	}

	// A native class can be None, so an unset optional of one is set with "Set to Value" rather than by picking a class (only Verse classes are picked)
	{
		const TSharedPtr<FPropertyNode> OptionalNode = static_cast<FPropertyHandleBase&>(*OptionalClass.Handle).GetPropertyNode();
		const RowHandle PurposeRow = StorageUi->FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID());
		RowHandle WidgetRow = InvalidRowHandle;
		// The container that ConstructWidget returns owns the widget row, so it has to outlive any use of the widget
		const TSharedPtr<SWidget> Container = StorageUi->ConstructWidget(PurposeRow, IUiProvider::EMatchApproach::LongestMatch, OptionalNode->GetRowHandle(),
			FMetaDataView(),
			[Storage, &OptionalClass, &WidgetRow](const FTypedElementWidgetConstructor&, RowHandle ConfiguredWidgetRow, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
			{
				Storage->AddColumn(ConfiguredWidgetRow, FPropertyHandleWidgetColumn{.PropertyHandle = OptionalClass.Handle});
				WidgetRow = ConfiguredWidgetRow;
			});
		const FTypedElementSlateWidgetReferenceColumn* const WidgetReference = Storage->IsRowAvailable(WidgetRow)
			? Storage->GetColumn<FTypedElementSlateWidgetReferenceColumn>(WidgetRow)
			: nullptr;
		const TSharedPtr<SWidget> Cell = WidgetReference ? WidgetReference->Widget.Pin() : nullptr;
		if (TestTrue(TEXT("An unset optional class is shown by the TEDS optional widget"), Cell.IsValid() && Cell->GetType() == TEXT("STedsOptionalPropertyWidget")))
		{
			TestFalse(TEXT("An unset native optional class isn't set by picking a class"), ContainsWidgetOfType(Cell.ToSharedRef(), TEXT("SComboButton")));
			TestTrue(TEXT("An unset native optional class is set with a button"), ContainsWidgetOfType(Cell.ToSharedRef(), TEXT("SButton")));
		}
	}

	// Only Verse class properties are tagged for the Verse class value widgets
	{
		const FOptionalProperty* const OptionalProperty = CastField<FOptionalProperty>(OptionalClass.Handle->GetProperty());
		const RowHandle ValueTypeRow = OptionalProperty ? Factory->AddRowForProperty(*Storage, *OptionalProperty->GetValueProperty()) : InvalidRowHandle;
		ON_SCOPE_EXIT
		{
			if (Storage->IsRowAvailable(ValueTypeRow))
			{
				Storage->RemoveRow(ValueTypeRow);
			}
		};
		if (TestTrue(TEXT("A row was added for the value property"), Storage->IsRowAvailable(ValueTypeRow)))
		{
			TestFalse(TEXT("A native class property isn't tagged as a Verse class value"), Storage->HasColumns<FPropertyVerseClassValueColumn>(ValueTypeRow));
		}
	}

	// The class rule the Verse class value picker shares with the class picker
	const UClass* const Interface = UPropertyEditorClassTestInterface::StaticClass();
	const UClass* const Implementer = UPropertyEditorClassTestImplementer::StaticClass();
	const UClass* const Unrelated = UPropertyEditorClassTestUnrelated::StaticClass();

	const FProperty* const ClassAllowAbstract = FindFProperty<FProperty>(UPropertyEditorClassTestOwner::StaticClass(), GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, ClassAllowAbstract));
	const FProperty* const ClassAllowAbstractFalse = FindFProperty<FProperty>(UPropertyEditorClassTestOwner::StaticClass(), GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, ClassAllowAbstractFalse));
	// Checked directly rather than through TestTrue, which static analysis can't see guards the dereferences below
	if (!ClassAllowAbstract || !ClassAllowAbstractFalse)
	{
		AddError(TEXT("The class properties don't exist"));
		return false;
	}

	TestTrue(TEXT("Base class: a class property with a MustImplement interface is based on the interface"), PropertyEditorUtils::GetClassPropertyBaseClass(*ClassAllowAbstract) == Interface);

	const TFunction<bool(const UClass&)> FilterAllowAbstract = PropertyEditorUtils::MakeClassPropertyFilter(*ClassAllowAbstract);
	const TFunction<bool(const UClass&)> FilterAllowAbstractFalse = PropertyEditorUtils::MakeClassPropertyFilter(*ClassAllowAbstractFalse);
	TestTrue(TEXT("Filter, AllowAbstract: the required interface itself is allowed"), FilterAllowAbstract(*Interface));
	TestTrue(TEXT("Filter, AllowAbstract: an implementing class is allowed"), FilterAllowAbstract(*Implementer));
	TestFalse(TEXT("Filter, AllowAbstract: an unrelated class is rejected"), FilterAllowAbstract(*Unrelated));
	TestFalse(TEXT("Filter, AllowAbstract=false: the required interface itself is rejected"), FilterAllowAbstractFalse(*Interface));
	TestTrue(TEXT("Filter, AllowAbstract=false: an implementing class is allowed"), FilterAllowAbstractFalse(*Implementer));

	// FField's operator new sets the field class that CastField reads, so the property can't live on the stack.
	const TUniquePtr<FVerseClassProperty> VerseClassProperty = MakeUnique<FVerseClassProperty>(FFieldVariant(), TEXT("VerseClass"));
	VerseClassProperty->SetMetaClass(UObject::StaticClass());
	VerseClassProperty->bRequiresConcrete = true;
	TestFalse(TEXT("Filter, Verse concrete requirement: a native class isn't concrete in the Verse sense"), PropertyEditorUtils::MakeClassPropertyFilter(*VerseClassProperty)(*Implementer));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPropertyEditorTests_VerseClassConstraints, "PropertyEditor.ClassPicker.VerseClassConstraints", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPropertyEditorTests_VerseClassConstraints::RunTest(const FString& Parameters)
{
	// Native classes are neither concrete nor castable in the Verse sense, so they only pass when nothing is required.
	const UClass* const NativeClass = UPropertyEditorClassTestImplementer::StaticClass();

	const FProperty* const ClassProperty = FindFProperty<FProperty>(UPropertyEditorClassTestOwner::StaticClass(), GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, ClassAllowAbstract));
	if (!TestNotNull(TEXT("The class property exists"), ClassProperty))
	{
		return false;
	}
	TestTrue(TEXT("A non-Verse class property places no requirement"), PropertyEditorHelpers::SatisfiesVerseClassConstraints(*NativeClass, *ClassProperty));

	// FField's operator new sets the field class that CastField reads, so the property can't live on the stack.
	const TUniquePtr<FVerseClassProperty> VerseClassProperty = MakeUnique<FVerseClassProperty>(FFieldVariant(), TEXT("VerseClass"));
	TestTrue(TEXT("A Verse class property with no requirement accepts the class"), PropertyEditorHelpers::SatisfiesVerseClassConstraints(*NativeClass, *VerseClassProperty));

	VerseClassProperty->bRequiresConcrete = true;
	TestFalse(TEXT("A concrete requirement rejects a class that isn't concrete"), PropertyEditorHelpers::SatisfiesVerseClassConstraints(*NativeClass, *VerseClassProperty));

	VerseClassProperty->bRequiresConcrete = false;
	VerseClassProperty->bRequiresCastable = true;
	TestFalse(TEXT("A castable requirement rejects a class that isn't castable"), PropertyEditorHelpers::SatisfiesVerseClassConstraints(*NativeClass, *VerseClassProperty));

	UVerseClass* const VerseClass = NewObject<UVerseClass>(GetTransientPackage(), NAME_None, RF_Transient);
	VerseClass->SetSuperStruct(UObject::StaticClass());
	ON_SCOPE_EXIT
	{
		VerseClass->MarkAsGarbage();
	};

	VerseClass->SolClassFlags = VCLASS_Concrete;
	VerseClassProperty->bRequiresCastable = false;
	VerseClassProperty->bRequiresConcrete = true;
	TestTrue(TEXT("A concrete requirement accepts a concrete Verse class"), PropertyEditorHelpers::SatisfiesVerseClassConstraints(*VerseClass, *VerseClassProperty));

	VerseClassProperty->bRequiresConcrete = false;
	VerseClassProperty->bRequiresCastable = true;
	TestFalse(TEXT("A castable requirement rejects a Verse class that is only concrete"), PropertyEditorHelpers::SatisfiesVerseClassConstraints(*VerseClass, *VerseClassProperty));

	VerseClass->SolClassFlags = VCLASS_Castable;
	TestTrue(TEXT("A castable requirement accepts a castable Verse class"), PropertyEditorHelpers::SatisfiesVerseClassConstraints(*VerseClass, *VerseClassProperty));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPropertyEditorTests_RedirectedAllowedClasses, "PropertyEditor.ObjectProperty.RedirectedAllowedClasses", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPropertyEditorTests_RedirectedAllowedClasses::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Private::ClassTests;

	UPropertyEditorClassTestOwner* const Owner = NewObject<UPropertyEditorClassTestOwner>();
	UTexture2D* const TestTexture = NewObject<UTexture2D>(GetTransientPackage());
	UPropertyEditorClassTestUnrelated* const UnrelatedObject = NewObject<UPropertyEditorClassTestUnrelated>(GetTransientPackage());

	const FTestPropertyHandle AllowedHandle = MakePropertyHandle(Owner, GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, ObjectWithRedirectedAllowedClass));
	const FTestPropertyHandle DisallowedHandle = MakePropertyHandle(Owner, GET_MEMBER_NAME_CHECKED(UPropertyEditorClassTestOwner, ObjectWithRedirectedDisallowedClass));
	if (!TestTrue(TEXT("Property handles were created"), AllowedHandle.Handle.IsValid() && DisallowedHandle.Handle.IsValid()))
	{
		return false;
	}

	TestEqual(TEXT("AllowedClasses follows CoreRedirects when setting an object value"),
		AllowedHandle.Handle->SetValue(FAssetData(TestTexture)), FPropertyAccess::Success);
	TestEqual(TEXT("AllowedClasses stores the assigned redirected class object"),
		Owner->ObjectWithRedirectedAllowedClass.Get(), static_cast<UObject*>(TestTexture));

	TestEqual(TEXT("AllowedClasses still rejects unrelated objects"),
		AllowedHandle.Handle->SetValue(FAssetData(UnrelatedObject)), FPropertyAccess::Fail);

	TestEqual(TEXT("DisallowedClasses follows CoreRedirects and rejects redirected class objects"),
		DisallowedHandle.Handle->SetValue(FAssetData(TestTexture)), FPropertyAccess::Fail);
	TestNull(TEXT("DisallowedClasses leaves property unset on rejected object"),
		Owner->ObjectWithRedirectedDisallowedClass.Get());

	TestEqual(TEXT("DisallowedClasses accepts unrelated objects"),
		DisallowedHandle.Handle->SetValue(FAssetData(UnrelatedObject)), FPropertyAccess::Success);
	TestEqual(TEXT("DisallowedClasses stores unrelated object"),
		Owner->ObjectWithRedirectedDisallowedClass.Get(), static_cast<UObject*>(UnrelatedObject));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
