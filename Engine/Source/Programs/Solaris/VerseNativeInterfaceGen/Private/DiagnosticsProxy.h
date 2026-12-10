// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Diagnostics/Diagnostics.h" // for CDiagnostics

namespace uLang { class CAstNode; }

/** Helper struct to make posting VNI related errors easier. */
struct FDiagnosticsProxy
{
	FDiagnosticsProxy(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics) :
		Diagnostics(InDiagnostics)
	{}

	struct FScopedDiagLocus
	{
		FScopedDiagLocus(FDiagnosticsProxy& InOwner, const Verse::Vst::Node* InVst)
			: Owner(InOwner)
		{
			InOwner.DiagnosticExprStack.Emplace(InVst);
		}
		FScopedDiagLocus(FDiagnosticsProxy& InOwner, const uLang::CAstNode* InAstNode)
			: Owner(InOwner)
		{
			InOwner.DiagnosticExprStack.Emplace(InAstNode);
		}
		~FScopedDiagLocus()
		{ 
			Owner.DiagnosticExprStack.Pop();  
		}
		FDiagnosticsProxy& Owner;
	};
	FScopedDiagLocus PushDiagnosticAst(const uLang::CAstNode* InAstNode)
	{
		return FScopedDiagLocus(*this, InAstNode);
	}
	FScopedDiagLocus PushDiagnosticVst(const Verse::Vst::Node* InVst)
	{
		return FScopedDiagLocus(*this, InVst);
	}

	template<typename... MessageArgsType>
	bool ConditionallyGlitch(bool bCondition, MessageArgsType&&... MessageArgs)
	{
		if (!bCondition)
		{
			AppendGlitch(MessageArgs...);
		}
		return bCondition;
	}

	template<typename... MessageArgsType>
	void AppendGlitch(MessageArgsType&&... MessageArgs)
	{
		uLang::CUTF8StringBuilder ErrMessage;
		ErrMessage.Append("VNI: ");
		ErrMessage.AppendFormat(uLang::ForwardArg<MessageArgsType>(MessageArgs)...);

		const uLang::SGlitchLocus* UserLocas = nullptr;
		if (DiagnosticExprStack.Num() > 0)
		{
			UserLocas = &DiagnosticExprStack.Top();
		}
		uLang::SGlitchLocus Locus = UserLocas ? *UserLocas : uLang::SGlitchLocus();
		Diagnostics->AppendGlitch(uLang::SGlitchResult(uLang::EDiagnostic::ErrToolchain_Injection, ErrMessage.MoveToString()), Move(Locus));
	}

	const uLang::TSRef<uLang::CDiagnostics> Diagnostics;
	uLang::TArray<uLang::SGlitchLocus> DiagnosticExprStack;
};