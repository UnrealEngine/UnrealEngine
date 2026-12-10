// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseDiagnostic.h"
#include "VerseDiagnosable.h"
#include "HAL/Platform.h"
#include "uLang/Common/Text/Unicode.h"
#if WITH_VERSE_BPVM
#include "VerseRuntimeType.h"
#endif
#include "VersePredicts.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMObjectPrinting.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{
	struct VObject;
}

namespace
{
	struct FDiagnosablePrintHandler : Verse::ObjectPrinting::FHandler
	{
		virtual bool TryStringHandle(UObject* Object, FUtf8StringBuilderBase& Builder, Verse::EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth) override
		{
			// If printing diagnostics, and the object implements diagnosable, delegate to (diagnosable:)GetDiagnosticString.
			if (Format == Verse::EValueStringFormat::Diagnostic
				&& Object->GetClass()->ImplementsInterface(verse::Udiagnosable::StaticClass()))
			{
				TInterfaceInstance<verse::diagnosable> Diagnosable(Object);
				if (TIfNoRuntimeError<TNonNullPtr<verse::diagnostic>> Result = Diagnosable->GetDiagnostic(verse::FExecutionContext::GetActiveContext()))
				{
					Builder << Result.GetValue()->String.Get();
					return true;
				}
			}
			return false;
		}
	};

	TSharedPtr<FDiagnosablePrintHandler> DiagnosablePrintHandler;

	verse::string GetPredictsDiagnosticString(const FVerseValue& Value)
	{
#if WITH_VERSE_BPVM
		auto&& GetCTypeDiagnosticString = [](const auto& TypedValue)
		{
			TUtf8StringBuilder<128> Builder;
			UE::Verse::Private::AppendDiagnosticStringForCType(Builder, TypedValue, 0);
			return FUtf8StringViewToVerseString(Builder.ToView());
		};

		if (!Value.IsInitialized())
		{
			return verse::string{"Uninitialized"};
		}
		if (Value.Is<bool>())
		{
			return GetCTypeDiagnosticString(Value.AsChecked<bool>());
		}
		if (Value.Is<int64>())
		{
			return GetCTypeDiagnosticString(Value.AsChecked<int64>());
		}
		if (Value.Is<double>())
		{
			return GetCTypeDiagnosticString(Value.AsChecked<double>());
		}
		if (Value.Is<verse::string>())
		{
			return GetCTypeDiagnosticString(Value.AsChecked<verse::string>());
		}
		if (UObject* Object = Value.ExtractUObject())
		{
			if (VersePredicts().ClientShouldAbortOnAccessOf(Object))
			{
				return verse::string{"<invalid object>"};
			}

			return FStringToVerseString(GetFullNameSafe(Object));
		}

		return verse::string{"<unavailable on clients>"};
#else
		unimplemented();
		return verse::string{};
#endif
	}
}

namespace verse
{
	TNonNullPtr<diagnostic> diagnostic::New(string&& String)
	{
		TNonNullPtr<diagnostic> Diagnostic = NewObject<diagnostic>();
		Diagnostic->String.Init(MoveTemp(String), Diagnostic.Get());
		return Diagnostic;
	}
}

namespace verse::Verse
{
	TNonNullPtr<diagnostic> ToDiagnostic(FVerseValue const& Value)
	{
		if (VersePredicts().IsRunningInClientPredictsContext())
		{
			return diagnostic::New(GetPredictsDiagnosticString(Value));
		}

		return diagnostic::New(Value.GetDiagnosticString());
	}

	void RegisterDiagnosableObjectPrinter()
	{
		DiagnosablePrintHandler = MakeShared<FDiagnosablePrintHandler>();
		::Verse::ObjectPrinting::RegisterHandler(DiagnosablePrintHandler.Get());
	}
	void DeregisterDiagnosableObjectPrinter()
	{
		if (DiagnosablePrintHandler.IsValid())
		{
			::Verse::ObjectPrinting::UnregisterHandler(DiagnosablePrintHandler.Get());
			DiagnosablePrintHandler.Reset();
		}
	}
}
