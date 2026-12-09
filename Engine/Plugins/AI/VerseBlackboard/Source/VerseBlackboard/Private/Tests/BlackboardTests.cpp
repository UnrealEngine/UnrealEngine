// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/Blackboard/BlackboardAccess.h"
#include "AI/Blackboard/BlackboardChangeListener.h"
#include "AISystem.h"
#include "AITypes.h"
#include "AutoRTFM.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Bool.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Class.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Enum.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Float.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Int.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Name.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_NativeEnum.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Rotator.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_String.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Struct.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Vector.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BlackboardData.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "VerseString.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::VerseBlackboard::Tests
{
	const FName BoolKey("VerseBlackboardTest_Bool");
	const FName IntKey("VerseBlackboardTest_Int");
	const FName FloatKey("VerseBlackboardTest_Float");
	const FName StringKey("VerseBlackboardTest_String");
	const FName NameKey("VerseBlackboardTest_Name");
	const FName VectorKey("VerseBlackboardTest_Vector");
	const FName RotatorKey("VerseBlackboardTest_Rotator");
	const FName ObjectKey("VerseBlackboardTest_Object");
	const FName ActorObjectKey("VerseBlackboardTest_ActorObject");
	const FName ClassKey("VerseBlackboardTest_Class");
	const FName EnumKey("VerseBlackboardTest_Enum");
	const FName NativeEnumKey("VerseBlackboardTest_NativeEnum");
	const FName MissingKey("VerseBlackboardTest_Missing");

	/**
	 * A transient blackboard, parented and cached the way a loaded asset is. A new asset gets the SelfActor key in
	 * PostInitProperties, before Parent is set: a child drops it, as a loaded child does, or the parent chain is invalid.
	 */
	UBlackboardData* NewBlackboard(UBlackboardData* Parent = nullptr)
	{
		UBlackboardData* Blackboard = NewObject<UBlackboardData>(GetTransientPackage()
			, MakeUniqueObjectName(GetTransientPackage(), UBlackboardData::StaticClass(), TEXT("VerseBlackboardTest")), RF_Transient);
		if (Parent)
		{
			Blackboard->Keys.Reset();
		}
		Blackboard->Parent = Parent;
		Blackboard->UpdateKeyIDs();
		Blackboard->UpdateIfHasSynchronizedKeys();
		return Blackboard;
	}

	/** Appends a key to the Keys of Blackboard and returns its key type object. */
	template <typename TKeyClass>
	TKeyClass* AddKey(UBlackboardData& Blackboard, FName KeyName)
	{
		FBlackboardEntry& Entry = Blackboard.Keys.AddDefaulted_GetRef();
		Entry.EntryName = KeyName;
		TKeyClass* KeyType = NewObject<TKeyClass>(&Blackboard, NAME_None, RF_Transient);
		Entry.KeyType = KeyType;
		Blackboard.UpdateIfHasSynchronizedKeys();
		return KeyType;
	}

	/** A root asset with one key of each type that the Verse API reads and writes. */
	UBlackboardData* NewBlackboardWithAllTypes()
	{
		UBlackboardData* Blackboard = NewBlackboard();
		AddKey<UBlackboardKeyType_Bool>(*Blackboard, BoolKey);
		AddKey<UBlackboardKeyType_Int>(*Blackboard, IntKey);
		AddKey<UBlackboardKeyType_Float>(*Blackboard, FloatKey);
		AddKey<UBlackboardKeyType_String>(*Blackboard, StringKey);
		AddKey<UBlackboardKeyType_Name>(*Blackboard, NameKey);
		AddKey<UBlackboardKeyType_Vector>(*Blackboard, VectorKey);
		AddKey<UBlackboardKeyType_Rotator>(*Blackboard, RotatorKey);
		AddKey<UBlackboardKeyType_Object>(*Blackboard, ObjectKey)->BaseClass = UObject::StaticClass();
		AddKey<UBlackboardKeyType_Object>(*Blackboard, ActorObjectKey)->BaseClass = AActor::StaticClass();
		AddKey<UBlackboardKeyType_Class>(*Blackboard, ClassKey)->BaseClass = AActor::StaticClass();
		AddKey<UBlackboardKeyType_Enum>(*Blackboard, EnumKey);
		AddKey<UBlackboardKeyType_NativeEnum>(*Blackboard, NativeEnumKey);
		return Blackboard;
	}

	/** A Game world with a UAISystem, the way blackboard components run in PIE, torn down on destruction. */
	class FGameWorld
	{
	public:
		FGameWorld(const FGameWorld&) = delete;
		FGameWorld& operator=(const FGameWorld&) = delete;

		FGameWorld()
		{
			const FName WorldName = MakeUniqueObjectName(nullptr, UWorld::StaticClass(), TEXT("VerseBlackboardTestWorld")
				, EUniqueObjectNameOptions::GloballyUnique);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			// the default values CreateWorld applies give an AI system to editor worlds only
			const UWorld::InitializationValues IVS = UWorld::InitializationValues()
				.CreatePhysicsScene(true).ShouldSimulatePhysics(false).EnableTraceCollision(true).CreateNavigation(false).CreateAISystem(true);
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, WorldName, GetTransientPackage()
				, /*bAddToRoot*/ true, SP_NumPlatforms, &IVS);
			WorldContext.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}

		~FGameWorld()
		{
			for (AActor* Actor : FActorRange(World))
			{
				if (Actor)
				{
					Actor->RouteEndPlay(EEndPlayReason::LevelTransition);
				}
			}
			GEngine->ShutdownWorldNetDriver(World);
			World->DestroyWorld(/*bInformEngineOfWorld*/ false);
			GEngine->DestroyWorldContext(World);
			World->RemoveFromRoot();
		}

		/** A registered blackboard component on a new actor, initialized on Asset. */
		UBlackboardComponent* SpawnBlackboardComponent(UBlackboardData& Asset) const
		{
			AActor* Actor = World->SpawnActor<AActor>();
			if (!Actor)
			{
				return nullptr;
			}
			UBlackboardComponent* Component = NewObject<UBlackboardComponent>(Actor);
			Component->RegisterComponent();
			Component->InitializeBlackboard(Asset);
			return Component;
		}

		UWorld* World = nullptr;
	};

	/** Records the key names that a listener reports. The owner object stays alive as long as the recorder. */
	struct FChangeRecorder
	{
		FChangeRecorder()
			: Owner(NewObject<UBlackboardData>(GetTransientPackage(), NAME_None, RF_Transient))
		{
		}

		TStrongObjectPtr<UObject> Owner;
		TArray<FName> ChangedKeys;
	};

	/** Runs the reports of the writes made outside a transaction, which the listener defers to the next tick. A report can queue another one, so it ticks twice. */
	void TickReports()
	{
		FTSTicker::GetCoreTicker().Tick(0.0f);
		FTSTicker::GetCoreTicker().Tick(0.0f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardKeyNameTest, "System.AI.VerseBlackboard.KeyName", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardKeyNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;

	const FName KnownName("VerseBlackboardTest_KnownKey");
	FName KeyName;
	TestTrue(TEXT("A name that a key can have converts"), TryMakeKeyName(FStringToVerseString(TEXT("VerseBlackboardTest_KnownKey")), KeyName));
	TestTrue(TEXT("The converted name is that name"), KeyName == KnownName);

	// Never added to the name table: only the FString of the GUID is created
	const FString UnknownText = FString::Printf(TEXT("VerseBlackboardTest_Unknown_%s"), *FGuid::NewGuid().ToString());
	FName UnchangedName = KnownName;
	TestFalse(TEXT("A name that no FName uses fails"), TryMakeKeyName(FStringToVerseString(UnknownText), UnchangedName));
	TestTrue(TEXT("A failed conversion leaves the name unchanged"), UnchangedName == KnownName);

	TestFalse(TEXT("An empty name fails"), TryMakeKeyName(FStringToVerseString(FString()), UnchangedName));

	const FString TooLongText = FString::ChrN(NAME_SIZE, TEXT('a'));
	TestFalse(TEXT("A key name of NAME_SIZE characters fails without a check"), TryMakeKeyName(FStringToVerseString(TooLongText), UnchangedName));

	FName NameValue = KnownName;
	TestFalse(TEXT("A name value of NAME_SIZE characters fails without a check"), TryMakeNameValue(FStringToVerseString(TooLongText), NameValue));
	TestTrue(TEXT("An empty name value converts"), TryMakeNameValue(FStringToVerseString(FString()), NameValue));
	TestTrue(TEXT("An empty name value is NAME_None"), NameValue.IsNone());
	TestTrue(TEXT("A new name value converts"), TryMakeNameValue(FStringToVerseString(UnknownText), NameValue));
	TestEqual(TEXT("A new name value keeps its text"), NameValue.ToString(), UnknownText);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardKeyTypesTest, "System.AI.VerseBlackboard.KeyTypes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardKeyTypesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;

	const auto TestKeyType = [this](const TCHAR* What, UClass* KeyClass, Eblackboard_key_type Expected)
	{
		const UBlackboardKeyType* KeyType = NewObject<UBlackboardKeyType>(GetTransientPackage(), KeyClass, NAME_None, RF_Transient);
		TestTrue(What, GetVerseKeyType(KeyType) == Expected);
	};

	TestKeyType(TEXT("Bool is Logic"), UBlackboardKeyType_Bool::StaticClass(), Eblackboard_key_type::Logic);
	TestKeyType(TEXT("Int is Integer"), UBlackboardKeyType_Int::StaticClass(), Eblackboard_key_type::Integer);
	TestKeyType(TEXT("Float is Float"), UBlackboardKeyType_Float::StaticClass(), Eblackboard_key_type::Float);
	TestKeyType(TEXT("String is String"), UBlackboardKeyType_String::StaticClass(), Eblackboard_key_type::String);
	TestKeyType(TEXT("Name is Name"), UBlackboardKeyType_Name::StaticClass(), Eblackboard_key_type::Name);
	TestKeyType(TEXT("Vector is Vector"), UBlackboardKeyType_Vector::StaticClass(), Eblackboard_key_type::Vector);
	TestKeyType(TEXT("Rotator is Rotation"), UBlackboardKeyType_Rotator::StaticClass(), Eblackboard_key_type::Rotation);
	TestKeyType(TEXT("Object is Object"), UBlackboardKeyType_Object::StaticClass(), Eblackboard_key_type::Object);
	TestKeyType(TEXT("Class is Class"), UBlackboardKeyType_Class::StaticClass(), Eblackboard_key_type::Class);
	TestKeyType(TEXT("Enum is Enum"), UBlackboardKeyType_Enum::StaticClass(), Eblackboard_key_type::Enum);
	TestKeyType(TEXT("NativeEnum is Other, as its value size is 0"), UBlackboardKeyType_NativeEnum::StaticClass(), Eblackboard_key_type::Other);
	TestKeyType(TEXT("Struct is Struct"), UBlackboardKeyType_Struct::StaticClass(), Eblackboard_key_type::Struct);
	TestTrue(TEXT("No key type is Other"), GetVerseKeyType(nullptr) == Eblackboard_key_type::Other);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardRoundTripTest, "System.AI.VerseBlackboard.RoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardData* Asset = NewBlackboardWithAllTypes();
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*Asset);
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}
	TestTrue(TEXT("The blackboard is ready"), IsReady(*Component));

	TestFalse(TEXT("An unset Vector key holds no value"), IsValueSet(*Component, VectorKey));
	TestFalse(TEXT("An unset Rotator key holds no value"), IsValueSet(*Component, RotatorKey));
	TestFalse(TEXT("An unset Object key holds no value"), IsValueSet(*Component, ObjectKey));

	bool bBoolValue = false;
	TestTrue(TEXT("Set Bool"), TrySetValue<UBlackboardKeyType_Bool>(*Component, BoolKey, true));
	TestTrue(TEXT("Get Bool"), TryGetValue<UBlackboardKeyType_Bool>(*Component, BoolKey, bBoolValue) && bBoolValue);

	int32 IntValue = 0;
	TestTrue(TEXT("Set Int"), TrySetIntValue(*Component, IntKey, -42));
	TestTrue(TEXT("Get Int"), TryGetValue<UBlackboardKeyType_Int>(*Component, IntKey, IntValue));
	TestEqual(TEXT("Int value"), IntValue, -42);

	float FloatValue = 0.0f;
	TestTrue(TEXT("Set Float"), TrySetValue<UBlackboardKeyType_Float>(*Component, FloatKey, 2.5f));
	TestTrue(TEXT("Get Float"), TryGetValue<UBlackboardKeyType_Float>(*Component, FloatKey, FloatValue));
	TestEqual(TEXT("Float value"), FloatValue, 2.5f);

	FString StringValue;
	TestTrue(TEXT("Set String"), TrySetValue<UBlackboardKeyType_String>(*Component, StringKey, FString(TEXT("Hello"))));
	TestTrue(TEXT("Get String"), TryGetValue<UBlackboardKeyType_String>(*Component, StringKey, StringValue));
	TestEqual(TEXT("String value"), StringValue, FString(TEXT("Hello")));

	FName NameValue;
	TestTrue(TEXT("Set Name"), TrySetValue<UBlackboardKeyType_Name>(*Component, NameKey, FName("VerseBlackboardTest_Value")));
	TestTrue(TEXT("Get Name"), TryGetValue<UBlackboardKeyType_Name>(*Component, NameKey, NameValue));
	TestTrue(TEXT("Name value"), NameValue == FName("VerseBlackboardTest_Value"));

	FVector VectorValue = FAISystem::InvalidLocation;
	const FVector Location(100.0, -200.0, 300.0);
	TestTrue(TEXT("Set Vector"), TrySetValue<UBlackboardKeyType_Vector>(*Component, VectorKey, Location));
	TestTrue(TEXT("Get Vector"), TryGetValue<UBlackboardKeyType_Vector>(*Component, VectorKey, VectorValue));
	TestEqual(TEXT("Vector value"), VectorValue, Location);
	TestTrue(TEXT("A set Vector key holds a value"), IsValueSet(*Component, VectorKey));

	FRotator RotatorValue = FAISystem::InvalidRotation;
	const FRotator Rotation(10.0, 20.0, 30.0);
	TestTrue(TEXT("Set Rotator"), TrySetValue<UBlackboardKeyType_Rotator>(*Component, RotatorKey, Rotation));
	TestTrue(TEXT("Get Rotator"), TryGetValue<UBlackboardKeyType_Rotator>(*Component, RotatorKey, RotatorValue));
	TestEqual(TEXT("Rotator value"), RotatorValue, Rotation);

	UObject* ObjectValue = nullptr;
	AActor* Actor = Component->GetOwner();
	TestTrue(TEXT("Set Object"), TrySetValue<UBlackboardKeyType_Object>(*Component, ObjectKey, Actor));
	TestTrue(TEXT("Get Object"), TryGetValue<UBlackboardKeyType_Object>(*Component, ObjectKey, ObjectValue));
	TestTrue(TEXT("Object value"), ObjectValue == Actor);

	uint8 EnumValue = 0;
	TestTrue(TEXT("Set Enum"), TrySetEnumValue(*Component, EnumKey, 7));
	TestTrue(TEXT("Get Enum"), TryGetEnumValue(*Component, EnumKey, EnumValue));
	TestEqual(TEXT("Enum value"), static_cast<int32>(EnumValue), 7);
	// The value size of a NativeEnum key is 0: a write would land one byte past the value memory
	TestFalse(TEXT("Set NativeEnum is refused"), TrySetEnumValue(*Component, NativeEnumKey, 9));
	EnumValue = 3;
	TestFalse(TEXT("Get NativeEnum is refused"), TryGetEnumValue(*Component, NativeEnumKey, EnumValue));
	TestEqual(TEXT("A refused NativeEnum get leaves the output"), static_cast<int32>(EnumValue), 3);

	TestFalse(TEXT("Get with another type fails"), TryGetValue<UBlackboardKeyType_Float>(*Component, IntKey, FloatValue));
	TestFalse(TEXT("Set with another type fails"), TrySetValue<UBlackboardKeyType_Float>(*Component, IntKey, 1.0f));
	TestFalse(TEXT("Enum get on an Int key fails"), TryGetEnumValue(*Component, IntKey, EnumValue));
	TestTrue(TEXT("A failed set keeps the value"), TryGetValue<UBlackboardKeyType_Int>(*Component, IntKey, IntValue) && IntValue == -42);

	FBlackboard::FKey KeyID = FBlackboard::InvalidKey;
	TestTrue(TEXT("A missing key is not found"), FindKey(*Component, MissingKey, KeyID) == nullptr);
	TestFalse(TEXT("Get of a missing key fails"), TryGetValue<UBlackboardKeyType_Int>(*Component, MissingKey, IntValue));
	TestFalse(TEXT("Set of a missing key fails"), TrySetIntValue(*Component, MissingKey, 1));
	TestFalse(TEXT("A missing key holds no value"), IsValueSet(*Component, MissingKey));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardRangesTest, "System.AI.VerseBlackboard.Ranges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardRangesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*NewBlackboardWithAllTypes());
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	int32 IntValue = 0;
	TestTrue(TEXT("The largest int32 is accepted"), TrySetIntValue(*Component, IntKey, MAX_int32));
	TestTrue(TEXT("The smallest int32 is accepted"), TrySetIntValue(*Component, IntKey, MIN_int32));
	TestFalse(TEXT("An int above the int32 range fails"), TrySetIntValue(*Component, IntKey, int64(MAX_int32) + 1));
	TestFalse(TEXT("An int below the int32 range fails"), TrySetIntValue(*Component, IntKey, int64(MIN_int32) - 1));
	TestTrue(TEXT("A refused int keeps the value"), TryGetValue<UBlackboardKeyType_Int>(*Component, IntKey, IntValue) && IntValue == MIN_int32);

	float FloatValue = 0.0f;
	// The out-of-range values go through a volatile: once TrySetFloatValue is inlined, a constant would reach its float cast
	// on the refused branch, and the compiler reports C4756 (overflow in constant arithmetic) there
	volatile double OutOfRangeFloat = double(MAX_flt) * 2.0;
	volatile double InfiniteFloat = std::numeric_limits<double>::infinity();
	TestTrue(TEXT("The largest float is accepted"), TrySetFloatValue(*Component, FloatKey, MAX_flt));
	TestTrue(TEXT("The smallest float is accepted"), TrySetFloatValue(*Component, FloatKey, -MAX_flt));
	TestFalse(TEXT("A value above the float range fails"), TrySetFloatValue(*Component, FloatKey, OutOfRangeFloat));
	TestFalse(TEXT("A value below the float range fails"), TrySetFloatValue(*Component, FloatKey, -OutOfRangeFloat));
	TestFalse(TEXT("Infinity fails"), TrySetFloatValue(*Component, FloatKey, InfiniteFloat));
	TestFalse(TEXT("NaN fails"), TrySetFloatValue(*Component, FloatKey, std::numeric_limits<double>::quiet_NaN()));
	TestTrue(TEXT("A refused float keeps the value"), TryGetValue<UBlackboardKeyType_Float>(*Component, FloatKey, FloatValue) && FloatValue == -MAX_flt);

	FVector VectorValue = FVector::ZeroVector;
	const FVector ValidLocation(1.0, 2.0, 3.0);
	TestTrue(TEXT("A valid vector is accepted"), TrySetVectorValue(*Component, VectorKey, ValidLocation));
	TestFalse(TEXT("The invalid location fails"), TrySetVectorValue(*Component, VectorKey, FAISystem::InvalidLocation));
	TestFalse(TEXT("A vector with a component of FLT_MAX fails"), TrySetVectorValue(*Component, VectorKey, FVector(1.0, MAX_flt, 3.0)));
	TestFalse(TEXT("A vector with a NaN component fails"), TrySetVectorValue(*Component, VectorKey, FVector(1.0, 2.0, std::numeric_limits<double>::quiet_NaN())));
	TestTrue(TEXT("A refused vector keeps the value"), TryGetValue<UBlackboardKeyType_Vector>(*Component, VectorKey, VectorValue) && VectorValue == ValidLocation);

	uint8 EnumValue = 0;
	TestTrue(TEXT("Enum 255 is accepted"), TrySetEnumValue(*Component, EnumKey, 255));
	TestFalse(TEXT("Enum 256 fails"), TrySetEnumValue(*Component, EnumKey, 256));
	TestFalse(TEXT("Enum -1 fails"), TrySetEnumValue(*Component, EnumKey, -1));
	TestTrue(TEXT("A refused enum keeps the value"), TryGetEnumValue(*Component, EnumKey, EnumValue) && EnumValue == 255);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardClearTest, "System.AI.VerseBlackboard.Clear", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardClearTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*NewBlackboardWithAllTypes());
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	TestTrue(TEXT("Set Vector"), TrySetValue<UBlackboardKeyType_Vector>(*Component, VectorKey, FVector(1.0, 2.0, 3.0)));
	TestTrue(TEXT("A set key holds a value"), IsValueSet(*Component, VectorKey));
	TestTrue(TEXT("Clear of a key succeeds"), TryClearValue(*Component, VectorKey));
	TestFalse(TEXT("A cleared key holds no value"), IsValueSet(*Component, VectorKey));
	TestTrue(TEXT("Clear of an empty key succeeds"), TryClearValue(*Component, VectorKey));
	TestFalse(TEXT("Clear of a missing key fails"), TryClearValue(*Component, MissingKey));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardListKeysTest, "System.AI.VerseBlackboard.ListKeys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardListKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardData* ParentAsset = NewBlackboard();
	AddKey<UBlackboardKeyType_Int>(*ParentAsset, IntKey);
	AddKey<UBlackboardKeyType_Bool>(*ParentAsset, BoolKey);
	UBlackboardData* ChildAsset = NewBlackboard(ParentAsset);
	AddKey<UBlackboardKeyType_Vector>(*ChildAsset, VectorKey);

	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*ChildAsset);
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	TArray<TTuple<FName, Eblackboard_key_type>> Keys;
	ListKeys(*Component, Keys);
	if (!TestEqual(TEXT("Every key of the parent chain is listed"), Keys.Num(), ChildAsset->GetNumKeys()))
	{
		return false;
	}

	for (int32 KeyIndex = 0; KeyIndex < Keys.Num(); ++KeyIndex)
	{
		TestEqual(FString::Printf(TEXT("Key %d is listed at its key ID"), KeyIndex), static_cast<int32>(ChildAsset->GetKeyID(Keys[KeyIndex].Get<0>())), KeyIndex);
	}

	const int32 IntIndex = Keys.IndexOfByPredicate([](const TTuple<FName, Eblackboard_key_type>& Key) { return Key.Get<0>() == IntKey; });
	const int32 VectorIndex = Keys.IndexOfByPredicate([](const TTuple<FName, Eblackboard_key_type>& Key) { return Key.Get<0>() == VectorKey; });
	TestTrue(TEXT("A parent key comes before a child key"), IntIndex != INDEX_NONE && VectorIndex != INDEX_NONE && IntIndex < VectorIndex);
	TestTrue(TEXT("The type of a parent key is listed"), IntIndex != INDEX_NONE && Keys[IntIndex].Get<1>() == Eblackboard_key_type::Integer);
	TestTrue(TEXT("The type of a child key is listed"), VectorIndex != INDEX_NONE && Keys[VectorIndex].Get<1>() == Eblackboard_key_type::Vector);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardListenerChangeTest, "System.AI.VerseBlackboard.Listener.Change", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardListenerChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*NewBlackboardWithAllTypes());
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	FChangeRecorder Recorder;
	FBlackboardChangeListener Listener(*Recorder.Owner, [&Recorder](FName KeyName) { Recorder.ChangedKeys.Add(KeyName); });
	Listener.SetBlackboard(Component);
	TickReports();
	TestTrue(TEXT("The listener observes the component"), Listener.GetBlackboard() == Component);

	TrySetIntValue(*Component, IntKey, 3);
	TestEqual(TEXT("A write outside a transaction reports nothing before the next tick"), Recorder.ChangedKeys.Num(), 0);
	TickReports();
	TestEqual(TEXT("A changed write reports once"), Recorder.ChangedKeys.Num(), 1);
	TestTrue(TEXT("The report names the key"), Recorder.ChangedKeys.Num() == 1 && Recorder.ChangedKeys[0] == IntKey);

	TrySetIntValue(*Component, IntKey, 3);
	TickReports();
	TestEqual(TEXT("An unchanged write reports nothing"), Recorder.ChangedKeys.Num(), 1);

	TrySetValue<UBlackboardKeyType_Vector>(*Component, VectorKey, FVector(1.0, 2.0, 3.0));
	TickReports();
	TestEqual(TEXT("A write of another key reports once"), Recorder.ChangedKeys.Num(), 2);

	TryClearValue(*Component, VectorKey);
	TickReports();
	TestEqual(TEXT("A clear of a set key reports once"), Recorder.ChangedKeys.Num(), 3);

	TryClearValue(*Component, VectorKey);
	TickReports();
	TestEqual(TEXT("A clear of an empty key reports nothing"), Recorder.ChangedKeys.Num(), 3);

	// Stands for a write of a behavior tree node
	Component->SetValueAsInt(IntKey, 5);
	TickReports();
	TestEqual(TEXT("A direct write on the component reports once"), Recorder.ChangedKeys.Num(), 4);

	Listener.SetBlackboard(Component);
	TrySetIntValue(*Component, IntKey, 6);
	TickReports();
	TestEqual(TEXT("Observing the same component again does not duplicate the reports"), Recorder.ChangedKeys.Num(), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardListenerRebindTest, "System.AI.VerseBlackboard.Listener.Rebind", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardListenerRebindTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardData* Asset = NewBlackboardWithAllTypes();
	UBlackboardComponent* FirstComponent = GameWorld.SpawnBlackboardComponent(*Asset);
	UBlackboardComponent* SecondComponent = GameWorld.SpawnBlackboardComponent(*Asset);
	if (!FirstComponent || !SecondComponent)
	{
		AddError(TEXT("The blackboard components were not created"));
		return false;
	}

	FChangeRecorder Recorder;
	FBlackboardChangeListener Listener(*Recorder.Owner, [&Recorder](FName KeyName) { Recorder.ChangedKeys.Add(KeyName); });
	Listener.SetBlackboard(FirstComponent);
	Listener.SetBlackboard(SecondComponent);
	TickReports();

	TrySetIntValue(*FirstComponent, IntKey, 1);
	TickReports();
	TestEqual(TEXT("A write on the previous component reports nothing"), Recorder.ChangedKeys.Num(), 0);

	TrySetIntValue(*SecondComponent, IntKey, 1);
	TickReports();
	TestEqual(TEXT("A write on the new component reports once"), Recorder.ChangedKeys.Num(), 1);

	Listener.SetBlackboard(nullptr);
	TestTrue(TEXT("The listener observes no component"), Listener.GetBlackboard() == nullptr);
	TrySetIntValue(*SecondComponent, IntKey, 2);
	TickReports();
	TestEqual(TEXT("A write after the observation stopped reports nothing"), Recorder.ChangedKeys.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardListenerAssetSwapTest, "System.AI.VerseBlackboard.Listener.AssetSwap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardListenerAssetSwapTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardData* FirstAsset = NewBlackboard();
	AddKey<UBlackboardKeyType_Int>(*FirstAsset, IntKey);
	UBlackboardData* SecondAsset = NewBlackboardWithAllTypes();
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*FirstAsset);
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	FChangeRecorder Recorder;
	FBlackboardChangeListener Listener(*Recorder.Owner, [&Recorder](FName KeyName) { Recorder.ChangedKeys.Add(KeyName); });
	Listener.SetBlackboard(Component);
	TickReports();

	if (!TestTrue(TEXT("The component uses the second asset"), Component->InitializeBlackboard(*SecondAsset)))
	{
		return false;
	}
	Listener.SetBlackboard(Component);
	TickReports();
	Recorder.ChangedKeys.Reset();

	TrySetValue<UBlackboardKeyType_Vector>(*Component, VectorKey, FVector(1.0, 2.0, 3.0));
	TickReports();
	TestEqual(TEXT("A key of the new asset reports once"), Recorder.ChangedKeys.Num(), 1);
	TestTrue(TEXT("The report names the key of the new asset"), Recorder.ChangedKeys.Num() == 1 && Recorder.ChangedKeys[0] == VectorKey);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardListenerTransactionTest, "System.AI.VerseBlackboard.Listener.Transaction", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardListenerTransactionTest::RunTest(const FString& Parameters)
{
#if UE_AUTORTFM
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		AddWarning(TEXT("The AutoRTFM runtime is disabled; the transaction test is skipped."));
		return true;
	}

	FGameWorld GameWorld;
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*NewBlackboardWithAllTypes());
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	FChangeRecorder Recorder;
	FBlackboardChangeListener Listener(*Recorder.Owner, [&Recorder](FName KeyName) { Recorder.ChangedKeys.Add(KeyName); });
	Listener.SetBlackboard(Component);
	TickReports();

	// Open memory is not rolled back, so the result of the write survives the abort
	bool bWrittenBeforeAbort = false;
	AutoRTFM::Transact([Component, &bWrittenBeforeAbort]
	{
		const bool bWritten = TrySetIntValue(*Component, IntKey, 11);
		AutoRTFM::Open([&bWrittenBeforeAbort, bWritten]
		{
			bWrittenBeforeAbort = bWritten;
		});
		AutoRTFM::AbortTransaction();
	});
	TestTrue(TEXT("The write that rolls back was accepted"), bWrittenBeforeAbort);
	TickReports();
	TestEqual(TEXT("A write that rolls back reports nothing"), Recorder.ChangedKeys.Num(), 0);
	int32 IntValue = 0;
	TestTrue(TEXT("A write that rolls back keeps the value"), TryGetValue<UBlackboardKeyType_Int>(*Component, IntKey, IntValue) && IntValue == 0);

	int32 NumReportsInTransaction = INDEX_NONE;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([Component, &Recorder, &NumReportsInTransaction]
	{
		TrySetIntValue(*Component, IntKey, 12);
		NumReportsInTransaction = Recorder.ChangedKeys.Num();
	});
	TestTrue(TEXT("The transaction commits"), Result == AutoRTFM::ETransactionResult::Committed);
	TestEqual(TEXT("A write in a transaction reports nothing before the commit"), NumReportsInTransaction, 0);
	TestEqual(TEXT("A committed write reports once"), Recorder.ChangedKeys.Num(), 1);
#else
	AddWarning(TEXT("This build has no AutoRTFM; the transaction test is skipped."));
#endif // UE_AUTORTFM
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardListenerReentrantTest, "System.AI.VerseBlackboard.Listener.Reentrant", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardListenerReentrantTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*NewBlackboardWithAllTypes());
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	FChangeRecorder Recorder;
	FBlackboardChangeListener Listener(*Recorder.Owner, [&Recorder, Component](FName KeyName)
	{
		Recorder.ChangedKeys.Add(KeyName);
		if (KeyName == IntKey)
		{
			TrySetValue<UBlackboardKeyType_Bool>(*Component, BoolKey, true);
		}
	});
	Listener.SetBlackboard(Component);
	TickReports();

	TrySetIntValue(*Component, IntKey, 1);
	TickReports();
	TestEqual(TEXT("The write and the nested write both report"), Recorder.ChangedKeys.Num(), 2);
	TestTrue(TEXT("The nested write reports its key"), Recorder.ChangedKeys.Contains(BoolKey));
	bool bBoolValue = false;
	TestTrue(TEXT("The nested write is stored"), TryGetValue<UBlackboardKeyType_Bool>(*Component, BoolKey, bBoolValue) && bBoolValue);

	// A report that rebinds the listener, as a Verse subscriber does by calling a getter: the asset changes before the write
	UBlackboardData* FirstAsset = NewBlackboard();
	AddKey<UBlackboardKeyType_Int>(*FirstAsset, IntKey);
	UBlackboardComponent* SwapComponent = GameWorld.SpawnBlackboardComponent(*FirstAsset);
	if (!SwapComponent)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	FChangeRecorder SwapRecorder;
	FBlackboardChangeListener* SwapListenerPtr = nullptr;
	FBlackboardChangeListener SwapListener(*SwapRecorder.Owner, [&SwapRecorder, &SwapListenerPtr, SwapComponent](FName KeyName)
	{
		SwapRecorder.ChangedKeys.Add(KeyName);
		SwapListenerPtr->SetBlackboard(SwapComponent);
	});
	SwapListenerPtr = &SwapListener;
	SwapListener.SetBlackboard(SwapComponent);
	TickReports();

	if (!TestTrue(TEXT("The component uses the second asset"), SwapComponent->InitializeBlackboard(*NewBlackboardWithAllTypes())))
	{
		return false;
	}

	TrySetValue<UBlackboardKeyType_Bool>(*SwapComponent, BoolKey, true);
	TickReports();
	TestEqual(TEXT("A write that rebinds from its report reports once"), SwapRecorder.ChangedKeys.Num(), 1);

	SwapListener.SetBlackboard(SwapComponent);
	TickReports();
	TrySetValue<UBlackboardKeyType_Vector>(*SwapComponent, VectorKey, FVector(1.0, 2.0, 3.0));
	TickReports();
	TestEqual(TEXT("The rebind is applied by the next call"), SwapRecorder.ChangedKeys.Num(), 2);
	TestTrue(TEXT("The report names the key of the new asset"), SwapRecorder.ChangedKeys.Num() == 2 && SwapRecorder.ChangedKeys[1] == VectorKey);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseBlackboardBaseClassTest, "System.AI.VerseBlackboard.BaseClass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseBlackboardBaseClassTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseBlackboard;
	using namespace UE::VerseBlackboard::Tests;

	FGameWorld GameWorld;
	UBlackboardData* Asset = NewBlackboardWithAllTypes();
	UBlackboardComponent* Component = GameWorld.SpawnBlackboardComponent(*Asset);
	if (!Component)
	{
		AddError(TEXT("The blackboard component was not created"));
		return false;
	}

	AActor* Actor = Component->GetOwner();
	UObject* ObjectValue = nullptr;
	TestTrue(TEXT("An actor is accepted by an AActor key"), TrySetObjectValue(*Component, ActorObjectKey, Actor));
	TestFalse(TEXT("An object that is not an actor is refused by an AActor key"), TrySetObjectValue(*Component, ActorObjectKey, Asset));
	TestTrue(TEXT("A refused object keeps the value"), TryGetValue<UBlackboardKeyType_Object>(*Component, ActorObjectKey, ObjectValue) && ObjectValue == Actor);
	TestTrue(TEXT("Any object is accepted by a UObject key"), TrySetObjectValue(*Component, ObjectKey, Asset));
	TestTrue(TEXT("A null object is accepted"), TrySetObjectValue(*Component, ActorObjectKey, nullptr));
	TestFalse(TEXT("An object write on a key of another type fails"), TrySetObjectValue(*Component, IntKey, Actor));

	UClass* ClassValue = nullptr;
	TestTrue(TEXT("A child class is accepted by an AActor class key"), TrySetClassValue(*Component, ClassKey, AActor::StaticClass()));
	TestFalse(TEXT("A class that is not a child is refused"), TrySetClassValue(*Component, ClassKey, UBlackboardData::StaticClass()));
	TestTrue(TEXT("A refused class keeps the value"), TryGetValue<UBlackboardKeyType_Class>(*Component, ClassKey, ClassValue) && ClassValue == AActor::StaticClass());
	TestFalse(TEXT("A class write on a key of another type fails"), TrySetClassValue(*Component, IntKey, AActor::StaticClass()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
