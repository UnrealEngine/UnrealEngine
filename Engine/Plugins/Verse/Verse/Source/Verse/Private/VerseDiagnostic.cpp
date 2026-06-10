// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseDiagnostic.h"
#include "VerseDiagnosable.h"
#include "HAL/Platform.h"
#include "uLang/Common/Text/Unicode.h"
#include "Verse.Verse.gen.h"
#include "Verse.diagnosable.gen.ipp"
#include "Verse.diagnostic.gen.ipp"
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
				&& Object->GetClass()->ImplementsInterface(verse::diagnosable::StaticClass()))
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
