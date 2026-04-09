// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_TESTS

#include "UObject/Object.h"
#include "UObject/ScriptMacros.h"

#include "DynamicDelegateTestObject.generated.h"

UENUM()
namespace ETestUnscopedEnum
{
	enum Type : int
	{
		E1,
		E2
	};
}

DECLARE_DYNAMIC_DELEGATE            (FTestDynamicDelegate0);
DECLARE_DYNAMIC_DELEGATE_OneParam   (FTestDynamicDelegate1, int16, Int);
DECLARE_DYNAMIC_DELEGATE_TwoParams  (FTestDynamicDelegate2, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum);
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FTestDynamicDelegate3, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str);
DECLARE_DYNAMIC_DELEGATE_FourParams (FTestDynamicDelegate4, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr);
DECLARE_DYNAMIC_DELEGATE_FiveParams (FTestDynamicDelegate5, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name);
DECLARE_DYNAMIC_DELEGATE_SixParams  (FTestDynamicDelegate6, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool);
DECLARE_DYNAMIC_DELEGATE_SevenParams(FTestDynamicDelegate7, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool, TWeakObjectPtr<UDynamicDelegateTestObject>, WeakPtr);

DECLARE_DYNAMIC_MULTICAST_DELEGATE            (FTestDynamicMulticastDelegate0);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam   (FTestDynamicMulticastDelegate1, int16, Int);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams  (FTestDynamicMulticastDelegate2, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FTestDynamicMulticastDelegate3, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams (FTestDynamicMulticastDelegate4, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams (FTestDynamicMulticastDelegate5, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_SixParams  (FTestDynamicMulticastDelegate6, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_SevenParams(FTestDynamicMulticastDelegate7, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool, TWeakObjectPtr<UDynamicDelegateTestObject>, WeakPtr);

DECLARE_DYNAMIC_DELEGATE_RetVal            (int, FTestDynamicDelegateRetInt0);
DECLARE_DYNAMIC_DELEGATE_RetVal_OneParam   (int, FTestDynamicDelegateRetInt1, int16, Int);
DECLARE_DYNAMIC_DELEGATE_RetVal_TwoParams  (int, FTestDynamicDelegateRetInt2, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum);
DECLARE_DYNAMIC_DELEGATE_RetVal_ThreeParams(int, FTestDynamicDelegateRetInt3, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str);
DECLARE_DYNAMIC_DELEGATE_RetVal_FourParams (int, FTestDynamicDelegateRetInt4, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr);
DECLARE_DYNAMIC_DELEGATE_RetVal_FiveParams (int, FTestDynamicDelegateRetInt5, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name);
DECLARE_DYNAMIC_DELEGATE_RetVal_SixParams  (int, FTestDynamicDelegateRetInt6, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool);
DECLARE_DYNAMIC_DELEGATE_RetVal_SevenParams(int, FTestDynamicDelegateRetInt7, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool, TWeakObjectPtr<UDynamicDelegateTestObject>, WeakPtr);

DECLARE_DYNAMIC_DELEGATE_RetVal            (FString, FTestDynamicDelegateRetStr0);
DECLARE_DYNAMIC_DELEGATE_RetVal_OneParam   (FString, FTestDynamicDelegateRetStr1, int16, Int);
DECLARE_DYNAMIC_DELEGATE_RetVal_TwoParams  (FString, FTestDynamicDelegateRetStr2, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum);
DECLARE_DYNAMIC_DELEGATE_RetVal_ThreeParams(FString, FTestDynamicDelegateRetStr3, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str);
DECLARE_DYNAMIC_DELEGATE_RetVal_FourParams (FString, FTestDynamicDelegateRetStr4, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr);
DECLARE_DYNAMIC_DELEGATE_RetVal_FiveParams (FString, FTestDynamicDelegateRetStr5, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name);
DECLARE_DYNAMIC_DELEGATE_RetVal_SixParams  (FString, FTestDynamicDelegateRetStr6, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool);
DECLARE_DYNAMIC_DELEGATE_RetVal_SevenParams(FString, FTestDynamicDelegateRetStr7, int16, Int, ETestUnscopedEnum::Type, UnscopedEnum, FString, Str, const UDynamicDelegateTestObject*, Ptr, FName, Name, bool, bBool, TWeakObjectPtr<UDynamicDelegateTestObject>, WeakPtr);

DECLARE_DYNAMIC_DELEGATE_OneParam   (FTestDynamicDelegateOut1, int16&, Int);
DECLARE_DYNAMIC_DELEGATE_TwoParams  (FTestDynamicDelegateOut2, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum);
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FTestDynamicDelegateOut3, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str);
DECLARE_DYNAMIC_DELEGATE_FourParams (FTestDynamicDelegateOut4, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str, FName&, Name);
DECLARE_DYNAMIC_DELEGATE_FiveParams (FTestDynamicDelegateOut5, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str, FName&, Name, bool&, bBool);
DECLARE_DYNAMIC_DELEGATE_SixParams  (FTestDynamicDelegateOut6, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str, FName&, Name, bool&, bBool, TWeakObjectPtr<UDynamicDelegateTestObject>&, WeakPtr);

// Pointer out params aren't currently supported
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam   (FTestDynamicMulticastDelegateOut1, int16&, Int);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams  (FTestDynamicMulticastDelegateOut2, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FTestDynamicMulticastDelegateOut3, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams (FTestDynamicMulticastDelegateOut4, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str, FName&, Name);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams (FTestDynamicMulticastDelegateOut5, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str, FName&, Name, bool&, bBool);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_SixParams  (FTestDynamicMulticastDelegateOut6, int16&, Int, TEnumAsByte<ETestUnscopedEnum::Type>&, UnscopedEnum, FString&, Str, FName&, Name, bool&, bBool, TWeakObjectPtr<UDynamicDelegateTestObject>&, WeakPtr);

UCLASS()
class UDynamicDelegateTestObject : public UObject
{
	GENERATED_BODY()

public:
	UDynamicDelegateTestObject();

	UFUNCTION() void Func0();
	UFUNCTION() void Func1(int16 Int);
	UFUNCTION() void Func2(int16 Int, ETestUnscopedEnum::Type UnscopedEnum);
	UFUNCTION() void Func3(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str);
	UFUNCTION() void Func4(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr);
	UFUNCTION() void Func5(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name);
	UFUNCTION() void Func6(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool);
	UFUNCTION() void Func7(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool, TWeakObjectPtr<UDynamicDelegateTestObject> WeakPtr);

	UFUNCTION() void ConstFunc0() const;
	UFUNCTION() void ConstFunc1(int16 Int) const;
	UFUNCTION() void ConstFunc2(int16 Int, ETestUnscopedEnum::Type UnscopedEnum) const;
	UFUNCTION() void ConstFunc3(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str) const;
	UFUNCTION() void ConstFunc4(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr) const;
	UFUNCTION() void ConstFunc5(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name) const;
	UFUNCTION() void ConstFunc6(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool) const;
	UFUNCTION() void ConstFunc7(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool, TWeakObjectPtr<UDynamicDelegateTestObject> WeakPtr) const;

	UFUNCTION() int FuncRetInt0();
	UFUNCTION() int FuncRetInt1(int16 Int);
	UFUNCTION() int FuncRetInt2(int16 Int, ETestUnscopedEnum::Type UnscopedEnum);
	UFUNCTION() int FuncRetInt3(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str);
	UFUNCTION() int FuncRetInt4(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr);
	UFUNCTION() int FuncRetInt5(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name);
	UFUNCTION() int FuncRetInt6(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool);
	UFUNCTION() int FuncRetInt7(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool, TWeakObjectPtr<UDynamicDelegateTestObject> WeakPtr);

	UFUNCTION() FString FuncRetStr0();
	UFUNCTION() FString FuncRetStr1(int16 Int);
	UFUNCTION() FString FuncRetStr2(int16 Int, ETestUnscopedEnum::Type UnscopedEnum);
	UFUNCTION() FString FuncRetStr3(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str);
	UFUNCTION() FString FuncRetStr4(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr);
	UFUNCTION() FString FuncRetStr5(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name);
	UFUNCTION() FString FuncRetStr6(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool);
	UFUNCTION() FString FuncRetStr7(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool, TWeakObjectPtr<UDynamicDelegateTestObject> WeakPtr);

	UFUNCTION() int ConstFuncRetInt0() const;
	UFUNCTION() int ConstFuncRetInt1(int16 Int) const;
	UFUNCTION() int ConstFuncRetInt2(int16 Int, ETestUnscopedEnum::Type UnscopedEnum) const;
	UFUNCTION() int ConstFuncRetInt3(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str) const;
	UFUNCTION() int ConstFuncRetInt4(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr) const;
	UFUNCTION() int ConstFuncRetInt5(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name) const;
	UFUNCTION() int ConstFuncRetInt6(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool) const;
	UFUNCTION() int ConstFuncRetInt7(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool, TWeakObjectPtr<UDynamicDelegateTestObject> WeakPtr) const;

	UFUNCTION() FString ConstFuncRetStr0() const;
	UFUNCTION() FString ConstFuncRetStr1(int16 Int) const;
	UFUNCTION() FString ConstFuncRetStr2(int16 Int, ETestUnscopedEnum::Type UnscopedEnum) const;
	UFUNCTION() FString ConstFuncRetStr3(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str) const;
	UFUNCTION() FString ConstFuncRetStr4(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr) const;
	UFUNCTION() FString ConstFuncRetStr5(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name) const;
	UFUNCTION() FString ConstFuncRetStr6(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool) const;
	UFUNCTION() FString ConstFuncRetStr7(int16 Int, ETestUnscopedEnum::Type UnscopedEnum, FString Str, const UDynamicDelegateTestObject* Ptr, FName Name, bool bBool, TWeakObjectPtr<UDynamicDelegateTestObject> WeakPtr) const;

	// Pointer out params aren't currently supported
	UFUNCTION() void FuncOut1(int16& Int);
	UFUNCTION() void FuncOut2(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum);
	UFUNCTION() void FuncOut3(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str);
	UFUNCTION() void FuncOut4(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str, FName& Name);
	UFUNCTION() void FuncOut5(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str, FName& Name, bool& bBool);
	UFUNCTION() void FuncOut6(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str, FName& Name, bool& bBool, TWeakObjectPtr<UDynamicDelegateTestObject>& WeakPtr);

	// Pointer out params aren't currently supported
	UFUNCTION() void ConstFuncOut1(int16& Int) const;
	UFUNCTION() void ConstFuncOut2(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum) const;
	UFUNCTION() void ConstFuncOut3(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str) const;
	UFUNCTION() void ConstFuncOut4(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str, FName& Name) const;
	UFUNCTION() void ConstFuncOut5(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str, FName& Name, bool& bBool) const;
	UFUNCTION() void ConstFuncOut6(int16& Int, TEnumAsByte<ETestUnscopedEnum::Type>& UnscopedEnum, FString& Str, FName& Name, bool& bBool, TWeakObjectPtr<UDynamicDelegateTestObject>& WeakPtr) const;

	void RunTests();
};

#endif // WITH_TESTS

// Forward declaration still needed for .gen.cpp when building without tests
class UDynamicDelegateTestObject;
