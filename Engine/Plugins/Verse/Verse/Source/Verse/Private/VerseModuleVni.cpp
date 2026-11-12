// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseModuleVni.h"
#include "ClassifiableSubset.h"
#include "Misc/Optional.h"
#include "Verse.h"
#include "VerseDiagnostic.h"
#include "VerseProxyListenable.h"

namespace verse::Verse
{
// Helper method to forward a native_callable function
TIfNoRuntimeError<bool> CanCallerAccessEpicInternal(verse::FExecutionContext Context)
{
	return Verse_Verse_org_Verse_module_impl::CanCallerAccessEpicInternal(Context);
}
}

namespace verse
{
bool Verse_Verse_org_Verse_module_impl::CanCallerAccessEpicInternal_Impl()
{
	return verse::Verse::CanCallerAccessEpicInternal_Impl();
}

TOptional<verse::castable_type> Verse_Verse_org_Verse_module_impl::GetCastableFinalSuperClass(verse::type base_type, FVerseValue const& Instance)
{
	return verse::Verse::GetCastableFinalSuperClass(base_type, Instance);
}

TOptional<verse::castable_type> Verse_Verse_org_Verse_module_impl::GetCastableFinalSuperClassFromType(verse::type base_type, verse::type sub_type)
{
	return verse::Verse::GetCastableFinalSuperClassFromType(base_type, sub_type);
}

TOptional<EVerseTrue> Verse_Verse_org_Verse_module_impl::operator_U_2eIsOfType_U(FVerseValue const& InInstance, verse::castable_type query_type)
{
	return verse::Verse::operator_U_2eIsOfType_U(InInstance, query_type);
}

TNonNullPtr<verse::classifiable_subset> Verse_Verse_org_Verse_module_impl::MakeClassifiableSubset(TArray<FVerseValue> const& InElements)
{
	return verse::Verse::MakeClassifiableSubset(InElements);
}

TNonNullPtr<verse::classifiable_subset> Verse_Verse_org_Verse_module_impl::operator_U_2b_U(TNonNullPtr<verse::classifiable_subset> InSetL, TNonNullPtr<verse::classifiable_subset> InSetR)
{
	return verse::Verse::operator_U_2b_U(InSetL, InSetR);
}

TNonNullPtr<verse::classifiable_subset> Verse_Verse_org_Verse_module_impl::operator_U_2eFilterByType_U(TNonNullPtr<verse::classifiable_subset> InSet, verse::castable_type element_type)
{
	return verse::Verse::operator_U_2eFilterByType_U(InSet, element_type);
}

TNonNullPtr<verse::classifiable_subset_var> Verse_Verse_org_Verse_module_impl::MakeClassifiableSubsetVar(TArray<FVerseValue> const& InElements)
{
	return verse::Verse::MakeClassifiableSubsetVar(InElements);
}

TNonNullPtr<verse::classifiable_subset_key> Verse_Verse_org_Verse_module_impl::operator_U_2eAdd_U(TNonNullPtr<verse::classifiable_subset_var> InSet, FVerseValue const& InElement)
{
	return verse::Verse::operator_U_2eAdd_U(InSet, InElement);
}

TOptional<EVerseTrue> Verse_Verse_org_Verse_module_impl::operator_U_2eRemove_U(TNonNullPtr<verse::classifiable_subset_var> InSet, TNonNullPtr<verse::classifiable_subset_key> InKey)
{
	return verse::Verse::operator_U_2eRemove_U(InSet, InKey);
}

TNonNullPtr<verse::diagnostic> Verse_Verse_org_Verse_module_impl::ToDiagnostic(FVerseValue const& Value)
{
	return verse::Verse::ToDiagnostic(Value);
}

EVerseFalse Verse_Verse_org_Verse_module_impl::Err(verse::string const& Message)
{
	return verse::Verse::Err(Message);
}

TOptional<int64> Verse_Verse_org_Verse_module_impl::Ceil(double Val)
{
	return verse::Verse::Ceil(Val);
}

TOptional<int64> Verse_Verse_org_Verse_module_impl::Floor(double Val)
{
	return verse::Verse::Floor(Val);
}

TOptional<int64> Verse_Verse_org_Verse_module_impl::Round(double Val)
{
	return verse::Verse::Round(Val);
}

TOptional<int64> Verse_Verse_org_Verse_module_impl::Int(double Val)
{
	return verse::Verse::Int(Val);
}

verse::string Verse_Verse_org_Verse_module_impl::FloatToString(double Val)
{
	return verse::Verse::ToString(Val);
}

verse::string Verse_Verse_org_Verse_module_impl::IntToString(int64 Val)
{
	return verse::Verse::ToString(Val);
}

double Verse_Verse_org_Verse_module_impl::GetSecondsSinceEpoch()
{
	return verse::Verse::GetSecondsSinceEpoch();
}

verse::string Verse_Verse_org_Verse_module_impl::Localize(TNonNullPtr<verse::message> Message)
{
	return verse::Verse::Localize(Message);
}

TNonNullPtr<verse::message> Verse_Verse_org_Verse_module_impl::MessageJoin(TArray<TNonNullPtr<verse::message>> const& Messages, TNonNullPtr<verse::message> Separator)
{
	return verse::Verse::Join(Messages, Separator);
}

TNonNullPtr<verse::message> Verse_Verse_org_Verse_module_impl::MakeMessageInternal(verse::string const& K, verse::string const& D, TMap<verse::string, TNonNullPtr<verse::localizable_value>> const& S)
{
	return verse::Verse::MakeMessageInternal(K, D, S);
}

TNonNullPtr<verse::message> Verse_Verse_org_Verse_module_impl::MakeMessageLiteral(verse::string const& K, verse::string const& D)
{
	return verse::Verse::MakeMessageLiteral(K, D);
}

int64 Verse_Verse_org_Verse_module_impl::Clamp(int64 Val, int64 A, int64 B)
{
	return verse::Verse::Clamp(Val, A, B);
}

double Verse_Verse_org_Verse_module_impl::Sqrt(double X)
{
	return verse::Verse::Sqrt(X);
}

double Verse_Verse_org_Verse_module_impl::Sin(double X)
{
	return verse::Verse::Sin(X);
}

double Verse_Verse_org_Verse_module_impl::Cos(double X)
{
	return verse::Verse::Cos(X);
}

double Verse_Verse_org_Verse_module_impl::Tan(double X)
{
	return verse::Verse::Tan(X);
}

double Verse_Verse_org_Verse_module_impl::ArcSin(double X)
{
	return verse::Verse::ArcSin(X);
}

double Verse_Verse_org_Verse_module_impl::ArcCos(double X)
{
	return verse::Verse::ArcCos(X);
}

double Verse_Verse_org_Verse_module_impl::ArcTan(double X)
{
	return verse::Verse::ArcTan(X);
}

double Verse_Verse_org_Verse_module_impl::ArcTan2(double Y, double X)
{
	return verse::Verse::ArcTan(Y, X);
}

double Verse_Verse_org_Verse_module_impl::Sinh(double X)
{
	return verse::Verse::Sinh(X);
}

double Verse_Verse_org_Verse_module_impl::Cosh(double X)
{
	return verse::Verse::Cosh(X);
}

double Verse_Verse_org_Verse_module_impl::Tanh(double X)
{
	return verse::Verse::Tanh(X);
}

double Verse_Verse_org_Verse_module_impl::ArSinh(double X)
{
	return verse::Verse::ArSinh(X);
}

double Verse_Verse_org_Verse_module_impl::ArCosh(double X)
{
	return verse::Verse::ArCosh(X);
}

double Verse_Verse_org_Verse_module_impl::ArTanh(double X)
{
	return verse::Verse::ArTanh(X);
}

double Verse_Verse_org_Verse_module_impl::Pow(double A, double B)
{
	return verse::Verse::Pow(A, B);
}

TOptional<int64> Verse_Verse_org_Verse_module_impl::Quotient(int64 X, int64 Y)
{
	return verse::Verse::Quotient(X, Y);
}

TOptional<int64> Verse_Verse_org_Verse_module_impl::Mod(int64 X, int64 Y)
{
	return verse::Verse::Mod(X, Y);
}

double Verse_Verse_org_Verse_module_impl::Exp(double X)
{
	return verse::Verse::Exp(X);
}

double Verse_Verse_org_Verse_module_impl::Ln(double X)
{
	return verse::Verse::Ln(X);
}

double Verse_Verse_org_Verse_module_impl::Lerp(double From, double To, double Parameter)
{
	return verse::Verse::Lerp(From, To, Parameter);
}

double Verse_Verse_org_Verse_module_impl::NextUp(double X)
{
	return verse::Verse::NextUp(X);
}

double Verse_Verse_org_Verse_module_impl::NextDown(double X)
{
	return verse::Verse::NextDown(X);
}

double Verse_Verse_org_Verse_module_impl::NextAfter(double A, double B)
{
	return verse::Verse::NextAfter(A, B);
}

verse::string Verse_Verse_org_Verse_module_impl::StringJoin(TArray<verse::string> const& Strings, verse::string const& Separator)
{
	return verse::Verse::Join(Strings, Separator);
}

verse::string Verse_Verse_org_Verse_module_impl::Char8ToString(verse::char8 Character)
{
	return verse::Verse::ToString(Character);
}

verse::string Verse_Verse_org_Verse_module_impl::Char32ToString(verse::char32 Character)
{
	return verse::Verse::ToString(Character);
}

TNonNullPtr<verse::proxy_listenable> Verse_Verse_org_Verse_module_impl::MakeProxyListenable(TInterfaceInstance<verse::listenable> L)
{
	return verse::Verse::MakeProxyListenable(L);
}

}
