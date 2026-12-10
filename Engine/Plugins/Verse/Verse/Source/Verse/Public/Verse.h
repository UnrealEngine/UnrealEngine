// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Templates/NonNullPointer.h"
#include "VerseString.h"
#include "VerseType.h"
#include "VerseValue.h"
#include "VerseVM/VVMVerseEnum.h"

#include "Verse.generated.h"

#define UE_API VERSE_API

namespace verse
{
class classifiable_subset;
class classifiable_subset_key;
class classifiable_subset_var;
class diagnostic;
class localizable_value;
class message;
}

namespace verse::Verse
{
// ClassifiableSubset.cpp
UE_API TOptional<EVerseTrue> operator_U_2eIsOfType_U(FVerseValue const& InInstance, verse::castable_type query_type);
UE_API TNonNullPtr<verse::classifiable_subset> MakeClassifiableSubset(TArray<FVerseValue> const& InElements);
UE_API TNonNullPtr<verse::classifiable_subset_var> MakeClassifiableSubsetVar(TArray<FVerseValue> const& InElements);
UE_API TNonNullPtr<verse::classifiable_subset_key> operator_U_2eAdd_U(TNonNullPtr<verse::classifiable_subset_var> InSet, FVerseValue const& InElement);
UE_API TOptional<EVerseTrue> operator_U_2eRemove_U(TNonNullPtr<verse::classifiable_subset_var> InSet, TNonNullPtr<classifiable_subset_key> InKey);
UE_API TNonNullPtr<verse::classifiable_subset> operator_U_2b_U(TNonNullPtr<classifiable_subset> InSetL, TNonNullPtr<classifiable_subset> InSetR);
UE_API TNonNullPtr<verse::classifiable_subset> operator_U_2eFilterByType_U(TNonNullPtr<classifiable_subset> InSet, verse::castable_type element_type);

// Verse.cpp
UE_API EVerseFalse Err(verse::string const& Message);
UE_API void Warn(verse::string const& Message);
UE_API TOptional<int64> Ceil(double Val);
UE_API TOptional<int64> Floor(double Val);
UE_API TOptional<int64> Round(double Val);
UE_API TOptional<int64> Int(double Val);
UE_API verse::string ToString(double Val);
UE_API verse::string ToString(int64 Val);
UE_API verse::string Localize(TNonNullPtr<verse::message> Message);
UE_API TNonNullPtr<verse::message> Join(TArray<TNonNullPtr<verse::message>> const& Messages, TNonNullPtr<verse::message> Separator);
UE_API TNonNullPtr<verse::message> MakeMessageInternal(verse::string const& Key, verse::string const& DefaultText, TMap<verse::string, TNonNullPtr<verse::localizable_value>> const& Substitutions);
UE_API TNonNullPtr<verse::message> MakeMessageLiteral(verse::string const& Key, verse::string const& DefaultText);

UE_API double GetSecondsSinceEpoch();
UE_API bool CanCallerAccessEpicInternal_Impl();
UE_API TOptional<verse::castable_type> GetCastableFinalSuperClassFromType(verse::type base_type, verse::type sub_type);
UE_API TOptional<verse::castable_type> GetCastableFinalSuperClass(verse::type base_type, const FVerseValue& Instance);

// VerseDiagnostic.cpp
UE_API TNonNullPtr<verse::diagnostic> ToDiagnostic(FVerseValue const& Value);

// VerseMath.cpp
UE_API int64 Clamp(int64 Val, int64 A, int64 B);
UE_API double Sqrt(double Val);
UE_API double Sin(double X);
UE_API double Cos(double X);
UE_API double Tan(double X);
UE_API double ArcSin(double X);
UE_API double ArcCos(double X);
UE_API double ArcTan(double X);
UE_API double Sinh(double X);
UE_API double Cosh(double X);
UE_API double Tanh(double X);
UE_API double ArSinh(double X);
UE_API double ArCosh(double X);
UE_API double ArTanh(double X);
UE_API double ArcTan(double X, double Y);
UE_API double Pow(double X, double Exponent);
UE_API TOptional<int64> Quotient(int64 X, int64 Y);
UE_API TOptional<int64> Mod(int64 X, int64 Y);
UE_API double Exp(double X);
UE_API double Ln(double X);
UE_API double Lerp(double X, double Y, double Parameter);
UE_API double NextUp(double X);
UE_API double NextDown(double X);
UE_API double NextAfter(double A, double B);

// VerseStringLib.cpp
UE_API verse::string Join(TArray<verse::string> const& Strings, verse::string const& Separator);
UE_API verse::string ToString(verse::char8 Char);
UE_API verse::string ToString(verse::char32 Char);
} // namespace verse::Verse

/**
 * Native BPVM implementations of synchronous, infallible /Verse.org/Verse math functions,
 * registered with VerseNative.
 */
UCLASS()
class UVerseMathIntrinsics : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION() static double ClampFloat(double Val, double A, double B);
	UFUNCTION() static int64 ClampInt(int64 Val, int64 A, int64 B);
	UFUNCTION() static int64 MinInt(int64 X, int64 Y);
	UFUNCTION() static int64 MaxInt(int64 X, int64 Y);
	UFUNCTION() static double MinFloat(double X, double Y);
	UFUNCTION() static double MaxFloat(double X, double Y);
	UFUNCTION() static double Sqrt(double X);
	UFUNCTION() static double Sin(double X);
	UFUNCTION() static double Cos(double X);
	UFUNCTION() static double Tan(double X);
	UFUNCTION() static double ArcSin(double X);
	UFUNCTION() static double ArcCos(double X);
	UFUNCTION() static double ArcTan(double X);
	UFUNCTION() static double ArcTan2(double Y, double X);
	UFUNCTION() static double Sinh(double X);
	UFUNCTION() static double Cosh(double X);
	UFUNCTION() static double Tanh(double X);
	UFUNCTION() static double ArSinh(double X);
	UFUNCTION() static double ArCosh(double X);
	UFUNCTION() static double ArTanh(double X);
	UFUNCTION() static double Pow(double A, double B);
	UFUNCTION() static double Exp(double X);
	UFUNCTION() static double Ln(double X);
	UFUNCTION() static double Log(double B, double X);
	UFUNCTION() static double Lerp(double From, double To, double Parameter);
	UFUNCTION() static double NextUp(double X);
	UFUNCTION() static double NextDown(double X);
	UFUNCTION() static double NextAfter(double From, double To);
	UFUNCTION() static int64 SgnInt(int64 Val);
	UFUNCTION() static double SgnFloat(double Val);
};

#undef UE_API
