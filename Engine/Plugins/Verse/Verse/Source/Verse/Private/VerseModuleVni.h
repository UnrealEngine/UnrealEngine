// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Localization/VerseMessage.h"
#include "VerseType.h"
#include "VerseModuleVni.generated.h"

namespace verse
{
class classifiable_subset;
class classifiable_subset_var;
class classifiable_subset_key;
class listenable;
class proxy_listenable;
class clock;

VMODULE(Verse = (name = "Verse"))
class Verse_Verse_org_Verse_module_impl : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable))
	static bool CanCallerAccessEpicInternal_Impl();

	UFUNCTION(Verse = (native_callable))
	static bool CanCallerAccessEpicInternal();

	UFUNCTION(Verse = (verse_callable, decides, name = "GetCastableFinalSuperClass(:base_type,:base_type where base_type)"))
	static TOptional<verse::castable_type> GetCastableFinalSuperClass(verse::type base_type, FVerseValue const& Instance);

	UFUNCTION(Verse = (verse_callable, decides, name = "GetCastableFinalSuperClassFromType(:base_type,:sub_type where base_type,sub_type)"))
	static TOptional<verse::castable_type> GetCastableFinalSuperClassFromType(verse::type base_type, verse::type sub_type);

	UFUNCTION(Verse = (verse_callable, decides, name = "operator'.IsOfType'(:t,:query_type where t,query_type)"))
	static TOptional<EVerseTrue> operator_U_2eIsOfType_U(FVerseValue const& InInstance, verse::castable_type query_type);

	UFUNCTION(Verse = (verse_callable, name = "MakeClassifiableSubset(:[]t where t)"))
	static TNonNullPtr<verse::classifiable_subset> MakeClassifiableSubset(TArray<FVerseValue> const& InElements);

	UFUNCTION(Verse = (verse_callable, name = "operator'+'(:(/Verse.org/Verse:)classifiable_subset(t),:(/Verse.org/Verse:)classifiable_subset(t) where t)"))
	static TNonNullPtr<verse::classifiable_subset> operator_U_2b_U(TNonNullPtr<verse::classifiable_subset> InSetL, TNonNullPtr<verse::classifiable_subset> InSetR);

	UFUNCTION(Verse = (verse_callable, name = "operator'.FilterByType'(:(/Verse.org/Verse:)classifiable_subset(t),:element_type where t,k,element_type)"))
	static TNonNullPtr<verse::classifiable_subset> operator_U_2eFilterByType_U(TNonNullPtr<verse::classifiable_subset> InSet, verse::castable_type element_type);

	UFUNCTION(Verse = (verse_callable, name = "MakeClassifiableSubsetVar(:[]t where t)"))
	static TNonNullPtr<verse::classifiable_subset_var> MakeClassifiableSubsetVar(TArray<FVerseValue> const& InElements);

	UFUNCTION(Verse = (verse_callable, name = "operator'.Add'(:(/Verse.org/Verse:)classifiable_subset_var(t),:t where t)"))
	static TNonNullPtr<verse::classifiable_subset_key> operator_U_2eAdd_U(TNonNullPtr<verse::classifiable_subset_var> InSet, FVerseValue const& InElement);

	UFUNCTION(Verse = (verse_callable, decides, name = "operator'.Remove'(:(/Verse.org/Verse:)classifiable_subset_var(t),:(/Verse.org/Verse:)classifiable_subset_key(t) where t)"))
	static TOptional<EVerseTrue> operator_U_2eRemove_U(TNonNullPtr<verse::classifiable_subset_var> InSet, TNonNullPtr<verse::classifiable_subset_key> InKey);

	UFUNCTION(Verse = (verse_callable))
	static TNonNullPtr<verse::diagnostic> ToDiagnostic(FVerseValue const& Value);

	UFUNCTION(Verse = (verse_callable))
	static EVerseFalse Err(verse::string const& Message);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> Ceil(double Val);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> Floor(double Val);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> Round(double Val);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> Int(double Val);

	UFUNCTION(Verse = (verse_callable, name = "ToString(:float)"))
	static verse::string FloatToString(double Val);

	UFUNCTION(Verse = (verse_callable))
	static double GetSecondsSinceEpoch();

	UFUNCTION(Verse = (verse_callable, name = "ToString(:int)"))
	static verse::string IntToString(int64 Val);

	UFUNCTION(Verse = (verse_callable))
	static verse::string Localize(TNonNullPtr<verse::message> Message);

	UFUNCTION(Verse = (verse_callable, name = "Join(:[](/Verse.org/Verse:)message,:(/Verse.org/Verse:)message)"))
	static TNonNullPtr<verse::message> MessageJoin(TArray<TNonNullPtr<verse::message>> const& Messages, TNonNullPtr<verse::message> Separator);

	UFUNCTION(Verse = (verse_callable))
	static TNonNullPtr<verse::message> MakeMessageInternal(verse::string const& K, verse::string const& D, TMap<verse::string, TNonNullPtr<verse::localizable_value>> const& S);

	// You may need to add 'verse = (name = "MakeMessageLiteral(:[]char,:[]char)")' if the verse name needs 'where' for a template type
	UFUNCTION(Verse = (verse_callable, read_only))
	static TNonNullPtr<verse::message> MakeMessageLiteral(verse::string const& K, verse::string const& D);

	UFUNCTION(Verse = (verse_callable))
	static int64 Clamp(int64 Val, int64 A, int64 B);

	UFUNCTION(Verse = (verse_callable))
	static double Sqrt(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Sin(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Cos(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Tan(double X);

	UFUNCTION(Verse = (verse_callable))
	static double ArcSin(double X);

	UFUNCTION(Verse = (verse_callable))
	static double ArcCos(double X);

	UFUNCTION(Verse = (verse_callable))
	static double ArcTan(double X);

	UFUNCTION(Verse = (verse_callable, name = "ArcTan(:float,:float)"))
	static double ArcTan2(double Y, double X);

	UFUNCTION(Verse = (verse_callable))
	static double Sinh(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Cosh(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Tanh(double X);

	UFUNCTION(Verse = (verse_callable))
	static double ArSinh(double X);

	UFUNCTION(Verse = (verse_callable))
	static double ArCosh(double X);

	UFUNCTION(Verse = (verse_callable))
	static double ArTanh(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Pow(double A, double B);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> Quotient(int64 X, int64 Y);

	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<int64> Mod(int64 X, int64 Y);

	UFUNCTION(Verse = (verse_callable))
	static double Exp(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Ln(double X);

	UFUNCTION(Verse = (verse_callable))
	static double Lerp(double From, double To, double Parameter);

	UFUNCTION(Verse = (verse_callable))
	static double NextUp(double X);

	UFUNCTION(Verse = (verse_callable))
	static double NextDown(double X);

	UFUNCTION(Verse = (verse_callable))
	static double NextAfter(double A, double B);

	UFUNCTION(Verse = (verse_callable, name = "Join(:[][]char,:[]char)"))
	static verse::string StringJoin(TArray<verse::string> const& Strings, verse::string const& Separator);

	UFUNCTION(Verse = (verse_callable, name = "ToString(:char)"))
	static verse::string Char8ToString(verse::char8 Character);

	UFUNCTION(Verse = (verse_callable, name = "ToString(:char32)"))
	static verse::string Char32ToString(verse::char32 Character);

	UFUNCTION(Verse = (verse_callable, name = "MakeProxyListenable(:(/Verse.org/Verse:)listenable(payload) where payload)"))
	static TNonNullPtr<verse::proxy_listenable> MakeProxyListenable(TInterfaceInstance<verse::listenable> L);


private:
	UPROPERTY()
	UE_VERSE_FIELD(TVal<double>, __VerseOnly_PiFloat, {});

	UPROPERTY()
	UE_VERSE_FIELD(TVal<TInterfaceInstance<verse::clock>>, __VerseOnly_SecondsSinceEpochClock, { EDefaultConstructNonNullPtr::UnsafeDoNotUse });
};

} // namespace verse
