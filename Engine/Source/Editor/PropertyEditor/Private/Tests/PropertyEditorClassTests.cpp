// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyEditorClassTests.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "ISinglePropertyView.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorHelpers.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "UserInterface/PropertyEditor/SPropertyEditorClass.h"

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

#endif // WITH_DEV_AUTOMATION_TESTS
