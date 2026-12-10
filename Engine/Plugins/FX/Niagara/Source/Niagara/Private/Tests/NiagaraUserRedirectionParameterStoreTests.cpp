// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraUserRedirectionParameterStore.h"

#include "NiagaraTypes.h"
#include "NiagaraVariant.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Curves/CurveFloat.h"
#include "Math/Box2D.h"
#include "UObject/BaseStructure.h"
#include "UObject/UnrealType.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraDataInterfaceColorCurve.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Niagara::ParameterStoreTests
{
	static const FVector TestPosition(1000000.0, -2500.5, 42.25);
	static const FVector StalePosition(-7.5, 300.0, -1000000.0);

	static FNiagaraVariable MakePositionVar(const FName Name)
	{
		return FNiagaraVariable(FNiagaraTypeDefinition::GetPositionDef(), Name);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionAddTest, "System.Plugins.Niagara.ParameterStore.Position Set With Add Round Trips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionAddTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	FNiagaraUserRedirectionParameterStore Store;
	TestTrue(TEXT("Set with bAdd created the parameter"), Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), true));
	TestNotEqual(TEXT("Parameter was added under the User namespace"), Store.IndexOf(MakePositionVar(TEXT("User.Foo"))), (int32)INDEX_NONE);

	const FVector* ShortNameValue = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Short name reads back a value"), ShortNameValue))
	{
		TestEqual(TEXT("Short name reads back what was written"), *ShortNameValue, TestPosition);
	}

	const FVector* NamespacedValue = Store.GetPositionParameterValue(FName(TEXT("User.Foo")));
	if (TestNotNull(TEXT("Namespaced name reads back a value"), NamespacedValue))
	{
		TestEqual(TEXT("Namespaced name reads back what was written"), *NamespacedValue, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNoRedirectTest, "System.Plugins.Niagara.ParameterStore.Position Set Before Redirect Survives Add",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNoRedirectTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// A write that lands before anything registers a redirect has to key the position data the way the later add will, or the add zeroes it.
	FNiagaraUserRedirectionParameterStore Store;
	TestFalse(TEXT("Set without add did not create the parameter"), Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false));
	Store.AddParameter(MakePositionVar(TEXT("Foo")), true, false, nullptr);

	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Value written before the redirect existed reads back"), Value))
	{
		TestEqual(TEXT("Adding the parameter did not zero the earlier write"), *Value, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNoAddReadBackTest, "System.Plugins.Niagara.ParameterStore.Position Set Without Add Reads Back",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNoAddReadBackTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// The setter keys an unresolved short name the way a later add will, so the getter has to look there as well.
	FNiagaraUserRedirectionParameterStore Store;
	Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false);

	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Short name reads back a write that added nothing"), Value))
	{
		TestEqual(TEXT("Short name reads back what was written"), *Value, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNoAddRemoveTest, "System.Plugins.Niagara.ParameterStore.Position Set Without Add Is Removable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNoAddRemoveTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// Removing by the caller's own name has to reach position data that was keyed under the namespaced name.
	FNiagaraUserRedirectionParameterStore Store;
	Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false);
	Store.RemoveParameter(MakePositionVar(TEXT("Foo")));

	TestNull(TEXT("Removal cleared the position data"), Store.GetPositionParameterValue(FName(TEXT("Foo"))));

	Store.AddParameter(MakePositionVar(TEXT("Foo")), true, false, nullptr);
	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Re-adding the parameter seeds position data"), Value))
	{
		TestEqual(TEXT("Re-adding the parameter zeroes it rather than restoring the removed value"), *Value, FVector::ZeroVector);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionOrphanDataTest, "System.Plugins.Niagara.ParameterStore.Position Orphan Data Does Not Shadow A Write",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionOrphanDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// Copies and old saved data can carry position data under a short name that owns no parameter, which must not win over a later write.
	FNiagaraParameterStore PlainStore;
	PlainStore.SetPositionParameterValue(StalePosition, FName(TEXT("Foo")), false);

	FNiagaraUserRedirectionParameterStore Store;
	Store = PlainStore;
	TestEqual(TEXT("Orphan data brought no parameter with it"), Store.IndexOf(MakePositionVar(TEXT("Foo"))), (int32)INDEX_NONE);

	Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false);
	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Short name reads back a value"), Value))
	{
		TestEqual(TEXT("Short name reads the latest write, not the orphan"), *Value, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionNamespacedSetTest, "System.Plugins.Niagara.ParameterStore.Position Namespaced Set Matches Short Name",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionNamespacedSetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	FNiagaraUserRedirectionParameterStore Store;
	Store.SetPositionParameterValue(TestPosition, FName(TEXT("User.Bar")), true);

	// IndexOf resolves short names through the redirect table, so the parameter set is what shows whether a duplicate was created.
	TArray<FNiagaraVariable> StoredParameters;
	Store.GetParameters(StoredParameters);
	if (TestEqual(TEXT("Namespaced set created exactly one parameter"), StoredParameters.Num(), 1))
	{
		TestEqual(TEXT("Parameter is stored under the namespaced name"), StoredParameters[0].GetName(), FName(TEXT("User.Bar")));
	}

	const FVector* ShortNameValue = Store.GetPositionParameterValue(FName(TEXT("Bar")));
	if (TestNotNull(TEXT("Short name reads back a namespaced write"), ShortNameValue))
	{
		TestEqual(TEXT("Short name agrees with the namespaced write"), *ShortNameValue, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStorePositionLegacyNameTest, "System.Plugins.Niagara.ParameterStore.Position Legacy Non Namespaced Parameter",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStorePositionLegacyNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::ParameterStoreTests;

	// Copying in a plain store can leave parameters that never went through the User namespacing, and those have no redirect to find.
	FNiagaraParameterStore PlainStore;
	PlainStore.AddParameter(MakePositionVar(TEXT("Foo")), true, false, nullptr);

	FNiagaraUserRedirectionParameterStore Store;
	Store = PlainStore;
	TestNotEqual(TEXT("Non namespaced parameter survived the copy"), Store.IndexOf(MakePositionVar(TEXT("Foo"))), (int32)INDEX_NONE);

	TestTrue(TEXT("Set wrote to the existing non namespaced parameter"), Store.SetPositionParameterValue(TestPosition, FName(TEXT("Foo")), false));
	TestEqual(TEXT("Set did not add a namespaced duplicate"), Store.IndexOf(MakePositionVar(TEXT("User.Foo"))), (int32)INDEX_NONE);

	const FVector* Value = Store.GetPositionParameterValue(FName(TEXT("Foo")));
	if (TestNotNull(TEXT("Non namespaced parameter reads back"), Value))
	{
		TestEqual(TEXT("Non namespaced parameter reads back what was written"), *Value, TestPosition);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStoreFloatShortNameTest, "Niagara.Runtime.ParameterStore.UserRedirection.Float Short Name Set With Add Round Trips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStoreFloatShortNameTest::RunTest(const FString& Parameters)
{
	// Value types other than positions go through the generic offset lookup, which must resolve short names through the same redirect.
	const FNiagaraVariable ShortVar(FNiagaraTypeDefinition::GetFloatDef(), FName(TEXT("Foo")));
	const FNiagaraVariable NamespacedVar(FNiagaraTypeDefinition::GetFloatDef(), FName(TEXT("User.Foo")));

	FNiagaraUserRedirectionParameterStore Store;
	TestTrue(TEXT("Set with bAdd created the parameter"), Store.SetParameterValue(4.5f, ShortVar, true));

	TArray<FNiagaraVariable> StoredParameters;
	Store.GetParameters(StoredParameters);
	if (TestEqual(TEXT("Short name set created exactly one parameter"), StoredParameters.Num(), 1))
	{
		TestEqual(TEXT("Parameter is stored under the namespaced name"), StoredParameters[0].GetName(), NamespacedVar.GetName());
	}

	TestEqual(TEXT("Short name reads back what was written"), Store.GetParameterValue<float>(ShortVar), 4.5f);
	TestEqual(TEXT("Namespaced name reads back what was written"), Store.GetParameterValue<float>(NamespacedVar), 4.5f);

	TestTrue(TEXT("Set through the namespaced name finds the parameter"), Store.SetParameterValue(-2.0f, NamespacedVar, false));
	TestEqual(TEXT("Short name sees the namespaced write"), Store.GetParameterValue<float>(ShortVar), -2.0f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraUserRedirectionStoreDataInterfaceShortNameTest, "Niagara.Runtime.ParameterStore.UserRedirection.Data Interface Short Name Resolves To Namespaced Parameter",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraUserRedirectionStoreDataInterfaceShortNameTest::RunTest(const FString& Parameters)
{
	// Data interfaces live in their own array, so the redirect has to reach that index as well as value offsets.
	const FNiagaraTypeDefinition CurveType(UNiagaraDataInterfaceCurve::StaticClass());
	const FNiagaraVariable ShortVar(CurveType, FName(TEXT("Curve")));
	const FNiagaraVariable NamespacedVar(CurveType, FName(TEXT("User.Curve")));
	TStrongObjectPtr<UNiagaraDataInterfaceCurve> Curve(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));

	FNiagaraUserRedirectionParameterStore Store;
	Store.AddParameter(ShortVar, false);
	TestNotEqual(TEXT("Parameter was added under the User namespace"), Store.IndexOf(NamespacedVar), (int32)INDEX_NONE);

	Store.SetDataInterface(Curve.Get(), ShortVar);
	TestTrue(TEXT("Namespaced name reads the data interface set by short name"), Store.GetDataInterface(NamespacedVar) == Curve.Get());
	TestTrue(TEXT("Short name reads the data interface back"), Store.GetDataInterface(ShortVar) == Curve.Get());
	TestEqual(TEXT("Only one data interface slot exists"), Store.GetDataInterfaces().Num(), 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreVariantPositionTest, "System.Plugins.Niagara.ParameterStore.Variant Position Values",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreVariantPositionTest::RunTest(const FString& Parameters)
{
	FNiagaraUserRedirectionParameterStore Store;
	const FNiagaraVariable Position(FNiagaraTypeDefinition::GetPositionDef(), FName("Position"));
	const FNiagaraVariable QualifiedPosition(FNiagaraTypeDefinition::GetPositionDef(), FName("User.Position"));
	Store.AddParameter(Position);
	const FVector Authored(1000000000.125, -2000000000.25, 3000000000.5);
	const FNiagaraVariant AuthoredValue(&Authored, sizeof(Authored));
	TestFalse(TEXT("Generic literal validation retains exact native size"), AuthoredValue.IsValidLiteral(Position.GetType()));
	TestTrue(TEXT("Authored position is a supported parameter value"), AuthoredValue.IsValidParameterValue(Position.GetType()));
	TestTrue(TEXT("Shared setter resolves the short name"), Store.SetParameterValue(Position, AuthoredValue));
	FNiagaraVariant Read;
	TestTrue(TEXT("Shared getter resolves the qualified name"), Store.GetParameterValue(QualifiedPosition, Read));
	FVector Actual = FVector::ZeroVector;
	TestTrue(TEXT("Authored value decodes"), Read.TryGetPosition(Actual));
	TestEqual(TEXT("Authored coordinates retain double precision"), Actual, Authored, 0.0f);

	const FVector Origin(1000000000.0, -2000000000.0, 3000000000.0);
	Store.ResolvePositions(FNiagaraLWCConverter(Origin));
	const FNiagaraPosition Simulation = Store.GetParameterValue<FNiagaraPosition>(QualifiedPosition);
	TestEqual(TEXT("Simulation position is relative to the LWC origin"), FVector3f(Simulation), FVector3f(0.125f, -0.25f, 0.5f));
	TestTrue(TEXT("Authored position remains readable after resolution"), Store.GetParameterValue(QualifiedPosition, Read));
	TestTrue(TEXT("Resolved store retains double position storage"), Read.IsValidLiteral(FNiagaraTypeHelper::GetVectorDef()));
	TestTrue(TEXT("Authored position decodes after resolution"), Read.TryGetPosition(Actual));
	TestEqual(TEXT("Resolution preserves authored coordinates"), Actual, Authored, 0.0f);

	const FNiagaraPosition Native(1.25f, -2.5f, 3.75f);
	TestTrue(TEXT("Shared setter accepts native float positions"), Store.SetParameterValue(QualifiedPosition, FNiagaraVariant(&Native, sizeof(Native))));
	TestTrue(TEXT("Shared getter resolves the short name"), Store.GetParameterValue(Position, Read));
	TestTrue(TEXT("Reads use double position storage"), Read.IsValidLiteral(FNiagaraTypeHelper::GetVectorDef()));
	TestTrue(TEXT("Promoted value decodes"), Read.TryGetPosition(Actual));
	TestEqual(TEXT("Float coordinates are promoted without rebasing"), Actual, FVector(Native));

	TestTrue(TEXT("Restore authored position before rename"), Store.SetParameterValue(Position, AuthoredValue));
	const FNiagaraVariable Renamed(Position.GetType(), FName("User.RenamedPosition"));
	Store.RenameParameter(QualifiedPosition, Renamed.GetName());
	TestTrue(TEXT("Renamed position is readable"), Store.GetParameterValue(Renamed, Read));
	TestTrue(TEXT("Renamed position decodes"), Read.TryGetPosition(Actual));
	TestEqual(TEXT("Rename preserves authored double precision"), Actual, Authored, 0.0f);
	TestNull(TEXT("Rename removes the old authored position"), Store.GetPositionParameterValue(QualifiedPosition.GetName()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreVariantRejectionTest, "System.Plugins.Niagara.ParameterStore.Variant Rejection Preserves Values",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreVariantRejectionTest::RunTest(const FString& Parameters)
{
	FNiagaraParameterStore Store;
	const FNiagaraVariable Position(FNiagaraTypeDefinition::GetPositionDef(), FName("Position"));
	const FVector Authored(1000000000.125, 2.25, -3.5);
	const FNiagaraVariant ValidValue(&Authored, sizeof(Authored));
	FNiagaraVariant Read = ValidValue;
	TestFalse(TEXT("Missing read is rejected"), Store.GetParameterValue(Position, Read));
	TestTrue(TEXT("Missing read preserves output"), Read == ValidValue);
	TestFalse(TEXT("Missing write is rejected"), Store.SetParameterValue(Position, ValidValue));
	TestEqual(TEXT("Missing write does not add a parameter"), Store.IndexOf(Position), INDEX_NONE);
	Store.AddParameter(Position);
	TestTrue(TEXT("Valid position is stored"), Store.SetParameterValue(Position, ValidValue));
#if WITH_EDITOR
	int32 Notifications = 0;
	const FDelegateHandle Handle = Store.AddOnChangedHandler(FNiagaraParameterStore::FOnChanged::FDelegate::CreateLambda([&Notifications]() { ++Notifications; }));
#endif
	const float Malformed[2] = {1.0f, 2.0f};
	for (const FNiagaraVariant& Invalid : {FNiagaraVariant(Malformed, sizeof(Malformed)), FNiagaraVariant(TObjectPtr<UObject>())})
	{
		FVector Decoded = Authored;
		TestFalse(TEXT("Invalid position payload does not decode"), Invalid.TryGetPosition(Decoded));
		TestEqual(TEXT("Failed decode preserves output"), Decoded, Authored);
		TestFalse(TEXT("Invalid position write is rejected"), Store.SetParameterValue(Position, Invalid));
		TestTrue(TEXT("Position remains readable"), Store.GetParameterValue(Position, Read));
		TestTrue(TEXT("Rejected write preserves authored value"), Read == ValidValue);
	}
#if WITH_EDITOR
	TestEqual(TEXT("Rejected writes do not notify"), Notifications, 0);
	Store.RemoveOnChangedHandler(Handle);
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraVariantAuthoredCopyTest, "System.Plugins.Niagara.Variant.Authored Parameter Copy",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraVariantAuthoredCopyTest::RunTest(const FString& Parameters)
{
	const FNiagaraTypeDefinition PositionType = FNiagaraTypeDefinition::GetPositionDef();
	const float Scalar = 1.25f;
	const FVector3f Vector(1.25f, -2.5f, 3.75f);
	const FVector Authored(1000000000.125, -2000000000.25, 3000000000.5);
	const float Malformed[2] = {1.0f, 2.0f};
	struct FCopyCase
	{
		const TCHAR* Description;
		FNiagaraTypeDefinition Type;
		FNiagaraVariant Value;
	};
	const FCopyCase Cases[] =
	{
		{TEXT("Scalar bytes are unchanged"), FNiagaraTypeDefinition::GetFloatDef(), FNiagaraVariant(&Scalar, sizeof(Scalar))},
		{TEXT("Vec3 remains float storage"), FNiagaraTypeDefinition::GetVec3Def(), FNiagaraVariant(&Vector, sizeof(Vector))},
		{TEXT("Authored position retains exact double bytes"), PositionType, FNiagaraVariant(&Authored, sizeof(Authored))},
		{TEXT("Malformed position bytes are preserved"), PositionType, FNiagaraVariant(Malformed, sizeof(Malformed))},
		{TEXT("Unset position remains unset"), PositionType, FNiagaraVariant()},
		{TEXT("Wrong position storage mode is preserved"), PositionType, FNiagaraVariant(TObjectPtr<UObject>())}
	};
	for (const FCopyCase& Case : Cases)
	{
		TestTrue(Case.Description, FNiagaraVariant::CopyForAuthoredParameter(Case.Type, Case.Value) == Case.Value);
	}

	TStrongObjectPtr<UObject> Object(NewObject<UCurveFloat>());
	const FNiagaraVariant ObjectCopy = FNiagaraVariant::CopyForAuthoredParameter(FNiagaraTypeDefinition(UObject::StaticClass()), FNiagaraVariant(TObjectPtr<UObject>(Object.Get())));
	if (TestTrue(TEXT("Object storage mode is retained"), ObjectCopy.GetMode() == ENiagaraVariantMode::Object))
	{
		TestEqual(TEXT("Object identity is retained"), ObjectCopy.GetUObject().Get(), Object.Get());
	}
	TStrongObjectPtr<UNiagaraDataInterfaceCurve> Interface(NewObject<UNiagaraDataInterfaceCurve>());
	const FNiagaraVariant InterfaceCopy = FNiagaraVariant::CopyForAuthoredParameter(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FNiagaraVariant(Interface.Get()));
	if (TestTrue(TEXT("DI storage mode is retained"), InterfaceCopy.GetMode() == ENiagaraVariantMode::DataInterface))
	{
		TestEqual(TEXT("DI identity is retained rather than duplicated"), InterfaceCopy.GetDataInterface(), static_cast<UNiagaraDataInterface*>(Interface.Get()));
	}

	const FNiagaraPosition Native(1.25f, -2.5f, 3.75f);
	const FNiagaraVariant Source(&Native, sizeof(Native));
	const FNiagaraVariant Promoted = FNiagaraVariant::CopyForAuthoredParameter(PositionType, Source);
	TestTrue(TEXT("Promotion retains the source mode and native bytes"), Source == FNiagaraVariant(&Native, sizeof(Native)));
	if (TestTrue(TEXT("Promoted position uses double storage"), Promoted.IsValidLiteral(FNiagaraTypeHelper::GetVectorDef())))
	{
		TestTrue(TEXT("Promotion preserves coordinates without rebasing"), Promoted.GetBytesValue<FVector>(FNiagaraTypeHelper::GetVectorDef()) == FVector(Native));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreLegacyPositionTest, "System.Plugins.Niagara.ParameterStore.Legacy Variant Position Writes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreLegacyPositionTest::RunTest(const FString& Parameters)
{
	FNiagaraUserRedirectionParameterStore Store;
	const FNiagaraVariable Position(FNiagaraTypeDefinition::GetPositionDef(), FName("Position"));
	const FVector Authored(1000000000.125, -2000000000.25, 3000000000.5);
	const FNiagaraVariant AuthoredValue(&Authored, sizeof(Authored));
	Store.SetParameter_InternalUseOnly(Position, AuthoredValue, true);
	if (const FVector* Read = Store.GetPositionParameterValue(Position.GetName()); TestNotNull(TEXT("Legacy add creates authored position data"), Read))
	{
		TestTrue(TEXT("Legacy double write preserves precision"), *Read == Authored);
	}

	const FNiagaraPosition Native(1.25f, -2.5f, 3.75f);
	Store.SetParameter_InternalUseOnly(Position, FNiagaraVariant(&Native, sizeof(Native)), false);
	if (const FVector* Read = Store.GetPositionParameterValue(Position.GetName()); TestNotNull(TEXT("Legacy float write is readable"), Read))
	{
		TestTrue(TEXT("Legacy float write promotes without rebasing"), *Read == FVector(Native));
	}

	const float Malformed[2] = {1.0f, 2.0f};
	AddExpectedError(TEXT("Malformed Variant for setting position data. Parameter was set to default/origin."), EAutomationExpectedErrorFlags::Contains, 2);
	for (const FNiagaraVariant& Invalid : {FNiagaraVariant(Malformed, sizeof(Malformed)), FNiagaraVariant(TObjectPtr<UObject>())})
	{
		Store.SetParameter_InternalUseOnly(Position, AuthoredValue, false);
		Store.SetParameter_InternalUseOnly(Position, Invalid, false);
		if (const FVector* Read = Store.GetPositionParameterValue(Position.GetName()); TestNotNull(TEXT("Legacy malformed write retains the parameter"), Read))
		{
			TestTrue(TEXT("Legacy malformed write resets authored coordinates to origin"), *Read == FVector::ZeroVector);
		}
		TestTrue(TEXT("Legacy malformed write resets simulation bytes to origin"), FVector3f(Store.GetParameterValue<FNiagaraPosition>(Position)) == FVector3f::ZeroVector);
	}
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreVariantLwcStructTest, "System.Plugins.Niagara.ParameterStore.Variant LWC Struct Values",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreVariantLwcStructTest::RunTest(const FString& Parameters)
{
	UScriptStruct* NativeStruct = TBaseStructure<FBox2D>::Get();
	UScriptStruct* SimulationStruct = FNiagaraTypeHelper::GetSWCStruct(NativeStruct);
	const FNiagaraTypeDefinition Type(NativeStruct);
	FNiagaraVariable Parameter(Type, FName("User.Bounds"));
	const FBox2D Initial(FVector2D(1.25, 2.5), FVector2D(4.5, 5.75));
	Parameter.SetValue(Initial);
	FNiagaraUserRedirectionParameterStore Store;
	Store.AddParameter(Parameter);
	if (!TestTrue(TEXT("Box fixture uses a native-to-simulation converter"), Store.GetStructConverter(Parameter).IsValid()))
	{
		return false;
	}

	const FNiagaraVariable ShortParameter(Type, FName("Bounds"));
	FNiagaraVariant Read;
	if (TestTrue(TEXT("Read converts an existing simulation payload"), Store.GetParameterValue(ShortParameter, Read))
		&& TestTrue(TEXT("Read returns native-sized bytes"), Read.IsValidLiteral(Type)))
	{
		const FBox2D Actual = Read.GetBytesValue<FBox2D>(Type);
		TestTrue(TEXT("Read restores native minimum"), Actual.Min == Initial.Min);
		TestTrue(TEXT("Read restores native maximum"), Actual.Max == Initial.Max);
		TestEqual(TEXT("Read preserves the trailing validity flag"), Actual.bIsValid, Initial.bIsValid);
	}

	const FBox2D Changed(FVector2D(-7.25, -8.5), FVector2D(10.25, 11.5));
	TestTrue(TEXT("Write accepts native struct bytes through a short name"), Store.SetParameterValue(ShortParameter, FNiagaraVariant(&Changed, sizeof(Changed))));
	const FStructProperty* MinimumProperty = FindFProperty<FStructProperty>(SimulationStruct, FName("Min"));
	const FStructProperty* MaximumProperty = FindFProperty<FStructProperty>(SimulationStruct, FName("Max"));
	const FBoolProperty* ValidProperty = FindFProperty<FBoolProperty>(SimulationStruct, FName("bIsValid"));
	const uint8* SimulationData = Store.GetParameterData(Parameter);
	if (TestNotNull(TEXT("Simulation minimum field exists"), MinimumProperty)
		&& TestNotNull(TEXT("Simulation maximum field exists"), MaximumProperty)
		&& TestNotNull(TEXT("Simulation validity field exists"), ValidProperty)
		&& TestNotNull(TEXT("Simulation bytes exist"), SimulationData))
	{
		TestTrue(TEXT("Write converts the simulation minimum"), *MinimumProperty->ContainerPtrToValuePtr<FVector2f>(SimulationData) == FVector2f(Changed.Min));
		TestTrue(TEXT("Write converts the simulation maximum"), *MaximumProperty->ContainerPtrToValuePtr<FVector2f>(SimulationData) == FVector2f(Changed.Max));
		TestEqual(TEXT("Write preserves the simulation validity flag"), ValidProperty->GetPropertyValue_InContainer(SimulationData), Changed.bIsValid);
	}
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreCopiedPositionTest, "System.Plugins.Niagara.ParameterStore.Copied Position Rename",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreCopiedPositionTest::RunTest(const FString& Parameters)
{
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition::GetPositionDef(), FName("User.Position"));
	const FVector Authored(1000000000.125, -2000000000.25, 3000000000.5);
	const FVector Origin(1000000000.0, -2000000000.0, 3000000000.0);
	FNiagaraUserRedirectionParameterStore Source;
	Source.SetPositionParameterValue(Authored, Parameter.GetName(), true);
	Source.ResolvePositions(FNiagaraLWCConverter(Origin));
	FNiagaraUserRedirectionParameterStore Destination;
	Source.CopyParametersTo(Destination, false);
	if (TestTrue(TEXT("Copied parameter exists"), Destination.IndexOf(Parameter) != INDEX_NONE))
	{
		TestTrue(TEXT("Copy also retains the resolved simulation coordinates"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(Parameter)) == FVector3f(0.125f, -0.25f, 0.5f));
	}
	FNiagaraVariant Read;
	TestTrue(TEXT("Copied position reads back"), Destination.GetParameterValue(Parameter, Read));
	TestTrue(TEXT("Copy retains authored bytes instead of simulation coordinates"), Read == FNiagaraVariant(&Authored, sizeof(Authored)));
	const FNiagaraVariable Renamed(Parameter.GetType(), FName("User.RenamedPosition"));
	Destination.RenameParameter(Parameter, FName("RenamedPosition"));
	if (TestTrue(TEXT("Renamed parameter exists"), Destination.IndexOf(Renamed) != INDEX_NONE))
	{
		TestTrue(TEXT("Rename retains resolved simulation coordinates before resolution"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(Renamed)) == FVector3f(0.125f, -0.25f, 0.5f));
	}
	TestTrue(TEXT("Copied position reads back after rename"), Destination.GetParameterValue(Renamed, Read));
	TestTrue(TEXT("Rename retains copied authored bytes"), Read == FNiagaraVariant(&Authored, sizeof(Authored)));
	Destination.ResolvePositions(FNiagaraLWCConverter(Origin));
	if (Destination.IndexOf(Renamed) != INDEX_NONE)
	{
		TestTrue(TEXT("Copied renamed position resolves relative to its origin"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(Renamed)) == FVector3f(0.125f, -0.25f, 0.5f));
	}
	return true;
}

#if WITH_EDITORONLY_DATA
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreCopiedConvertedPositionTest, "System.Plugins.Niagara.ParameterStore.Copied Converted Position",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreCopiedConvertedPositionTest::RunTest(const FString& Parameters)
{
	const FVector3f Coordinates(1.25f, -2.5f, 3.75f);
	FNiagaraVariable VectorParameter(FNiagaraTypeDefinition::GetVec3Def(), FName("User.Position"));
	VectorParameter.SetValue(Coordinates);
	FNiagaraUserRedirectionParameterStore Source;
	Source.AddParameter(VectorParameter);
	Source.ConvertParameterType(VectorParameter, FNiagaraTypeDefinition::GetPositionDef());

	FNiagaraUserRedirectionParameterStore Destination;
	Source.CopyParametersTo(Destination, false);
	const FNiagaraVariable PositionParameter(FNiagaraTypeDefinition::GetPositionDef(), VectorParameter.GetName());
	FNiagaraVariant Read;
	TestTrue(TEXT("Converted position reads back after copying"), Destination.GetParameterValue(PositionParameter, Read));
	const FVector Authored(Coordinates);
	TestTrue(TEXT("Copy retains the converted authored coordinates"), Read == FNiagaraVariant(&Authored, sizeof(Authored)));
	if (TestTrue(TEXT("Copied converted parameter exists"), Destination.IndexOf(PositionParameter) != INDEX_NONE))
	{
		TestTrue(TEXT("Copy retains the converted simulation coordinates"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(PositionParameter)) == Coordinates);
	}
	Destination.ResolvePositions(FNiagaraLWCConverter(FVector::ZeroVector));
	if (Destination.IndexOf(PositionParameter) != INDEX_NONE)
	{
		TestTrue(TEXT("Resolution retains the converted coordinates"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(PositionParameter)) == Coordinates);
	}
	return true;
}
#endif


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreStaticVariantTest, "System.Plugins.Niagara.ParameterStore.Static Variant Values",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreStaticVariantTest::RunTest(const FString& Parameters)
{
	const FNiagaraTypeDefinition Type = FNiagaraTypeDefinition::GetIntDef().ToStaticDef();
	const FNiagaraVariable Parameter(Type, FName("User.StaticCount"));
	const int32 Expected = 37;
	const FNiagaraVariant Value(&Expected, sizeof(Expected));
	TestFalse(TEXT("Static types remain outside the literal API"), Value.IsValidLiteral(Type));
	FNiagaraParameterStore Store;
	Store.AddParameter(Parameter);
	TestTrue(TEXT("Native static parameter accepts its value"), Store.SetParameterValue(Parameter, Value));
	FNiagaraVariant Read;
	TestTrue(TEXT("Native static parameter reads back"), Store.GetParameterValue(Parameter, Read));
	TestTrue(TEXT("Static parameter retains the supplied bytes"), Read == Value);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreVariantInterfaceFailureTest, "System.Plugins.Niagara.ParameterStore.Variant DI Copy Failure",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreVariantInterfaceFailureTest::RunTest(const FString& Parameters)
{
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FName("User.Curve"));
	TStrongObjectPtr<UNiagaraDataInterfaceCurve> Source(NewObject<UNiagaraDataInterfaceCurve>());
	TStrongObjectPtr<UNiagaraDataInterfaceColorCurve> Destination(NewObject<UNiagaraDataInterfaceColorCurve>());
	FNiagaraParameterStore Store;
	Store.AddParameter(Parameter, false);
	Store.SetDataInterface(Destination.Get(), Store.IndexOf(Parameter));
#if WITH_EDITOR
	int32 Notifications = 0;
	const FDelegateHandle Handle = Store.AddOnChangedHandler(FNiagaraParameterStore::FOnChanged::FDelegate::CreateLambda([&Notifications]() { ++Notifications; }));
#endif
	TestFalse(TEXT("Incompatible destination rejects the DI copy"), Store.SetParameterValue(Parameter, FNiagaraVariant(Source.Get())));
	TestEqual(TEXT("Rejected copy retains destination identity"), Store.GetDataInterface(Parameter), static_cast<UNiagaraDataInterface*>(Destination.Get()));
#if WITH_EDITOR
	TestEqual(TEXT("Rejected DI copy does not notify the store"), Notifications, 0);
	Store.RemoveOnChangedHandler(Handle);
#endif
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreVariantObjectNotificationTest, "System.Plugins.Niagara.ParameterStore.Variant Object Notification",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreVariantObjectNotificationTest::RunTest(const FString& Parameters)
{
	FNiagaraUserRedirectionParameterStore Store;
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition(UObject::StaticClass()), FName("User.Object"));
	const FNiagaraVariable ShortParameter(Parameter.GetType(), FName("Object"));
	Store.AddParameter(Parameter);
	TStrongObjectPtr<UCurveFloat> Object(NewObject<UCurveFloat>());
	int32 Notifications = 0;
	FNiagaraVariableBase ChangedParameter;
	const FDelegateHandle Handle = Store.OnParameterValueChanged().AddLambda([&Notifications, &ChangedParameter](FNiagaraVariableBase Changed)
	{
		++Notifications;
		ChangedParameter = Changed;
	});
	TestTrue(TEXT("Object write through short name succeeds"), Store.SetParameterValue(ShortParameter, FNiagaraVariant(TObjectPtr<UObject>(Object.Get()))));
	TestEqual(TEXT("Object write emits one parameter notification"), Notifications, 1);
	TestTrue(TEXT("Notification identifies the stored qualified parameter"), ChangedParameter == Parameter);
	TestEqual(TEXT("Object write retains reference identity"), Store.GetUObject(Store.IndexOf(Parameter)).Get(), static_cast<UObject*>(Object.Get()));
	Store.OnParameterValueChanged().Remove(Handle);
	return true;
}
#endif


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraParameterStoreBoundPositionCopyTest, "System.Plugins.Niagara.ParameterStore.Bound Position Copy To Resolved Store",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNiagaraParameterStoreBoundPositionCopyTest::RunTest(const FString& Parameters)
{
	const FNiagaraVariable Parameter(FNiagaraTypeDefinition::GetPositionDef(), FName("User.Position"));
	const FNiagaraLWCConverter Converter(FVector::ZeroVector);
	const FVector Propagated(42.0, 43.0, 44.0);
	FNiagaraParameterStore Producer;
	FNiagaraParameterStore Source;
	FNiagaraParameterStore Destination;
	Producer.SetPositionParameterValue(Propagated, Parameter.GetName(), true);
	Source.SetPositionParameterValue(FVector(1.0, 2.0, 3.0), Parameter.GetName(), true);
	Destination.SetPositionParameterValue(FVector(-1.0, -2.0, -3.0), Parameter.GetName(), true);
	Producer.ResolvePositions(Converter);
	Source.ResolvePositions(Converter);
	Destination.ResolvePositions(Converter);
	Producer.Bind(&Source);
	Producer.Tick();
	TestTrue(TEXT("Binding propagates the simulation position"), FVector3f(Source.GetParameterValue<FNiagaraPosition>(Parameter)) == FVector3f(Propagated));
	Source.CopyParametersTo(Destination, false);
	TestTrue(TEXT("Copy retains the propagated simulation position"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(Parameter)) == FVector3f(Propagated));
	Destination.ResolvePositions(Converter);
	TestTrue(TEXT("Resolving an existing destination retains the propagated position"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(Parameter)) == FVector3f(Propagated));
	const FVector OtherAuthored(1000000000.125, -2000000000.25, 3000000000.5);
	const FNiagaraVariable OtherParameter(Parameter.GetType(), FName("User.UnboundPosition"));
	Source.SetPositionParameterValue(OtherAuthored, OtherParameter.GetName(), true);
	Destination.SetPositionParameterValue(Propagated, Parameter.GetName());
	Destination.ResolvePositions(Converter);
	Source.CopyParametersTo(Destination, false);
	Destination.SetPositionParameterValue(FVector::ZeroVector, FName("User.OtherPosition"), true);
	Destination.ResolvePositions(Converter);
	TestTrue(TEXT("Later resolution preserves valid destination authored coordinates after a bound copy"), FVector3f(Destination.GetParameterValue<FNiagaraPosition>(Parameter)) == FVector3f(Propagated));
	FNiagaraVariant OtherValue;
	TestTrue(TEXT("Unbound position in the same source still reads after copying"), Destination.GetParameterValue(OtherParameter, OtherValue));
	TestTrue(TEXT("Unbound position retains authored precision"), OtherValue == FNiagaraVariant(&OtherAuthored, sizeof(OtherAuthored)));
	Producer.Unbind(&Source);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
