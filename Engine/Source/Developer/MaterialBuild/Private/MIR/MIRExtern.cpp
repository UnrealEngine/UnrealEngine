// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "MIR/MIRExtern.h"
#include "MIR/MIRCommon.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"

namespace MIR
{

//------------------------------------------------------------------------
//                        FExternAnalysisContext
//------------------------------------------------------------------------

void FExternAnalysisContext::AddGraphProperties(MIR::EGraphProperties GraphProperties)
{
	Extern_Internal->SetGraphProperties(GraphProperties);
}

MIR::FValue* FExternAnalysisContext::GetArgument(int32 Index) const
{
	return Extern_Internal->GetArguments()[Index];
}

int32 FExternAnalysisContext::GetNumArguments() const
{
	return Extern_Internal->GetArguments().Num();
}

void FExternPreAnalysisContext::SetArgument(int32 Index, MIR::FValue* Value)
{
	check(Value);
	TConstArrayView<MIR::FValue*> Arguments = Extern_Internal->GetArguments();
	check(Arguments.IsValidIndex(Index));
	Extern_Internal->Impl->SetArgument(Extern_Internal, Index, Value);
}

bool FExternAnalysisContext::CheckStage(EStage Stage, EStageMask AllowedStages, const TCHAR* DebugName)
{
	if ((1 << (uint32)Stage) & (uint32)AllowedStages)
	{
		return true;
	}
	Errorf(TEXT("%s is not valid in the %s stage."), DebugName, LexToString(Stage));
	return false;
}

//------------------------------------------------------------------------
//                        FExternSimpleHLSL
//------------------------------------------------------------------------

static MIR::FType ToType(EExternSimpleType Id)
{
	switch (Id)
	{
		case EExternSimpleType::Bool1:			return MIR::FType::MakePrimitive(EScalarKind::Boolean, 1, 1);
		case EExternSimpleType::Bool2:			return MIR::FType::MakePrimitive(EScalarKind::Boolean, 1, 2);
		case EExternSimpleType::Bool3:			return MIR::FType::MakePrimitive(EScalarKind::Boolean, 1, 3);
		case EExternSimpleType::Bool4:			return MIR::FType::MakePrimitive(EScalarKind::Boolean, 1, 4);
		case EExternSimpleType::Int1:			return MIR::FType::MakePrimitive(EScalarKind::Integer, 1, 1);
		case EExternSimpleType::Int2:			return MIR::FType::MakePrimitive(EScalarKind::Integer, 1, 2);
		case EExternSimpleType::Int3:			return MIR::FType::MakePrimitive(EScalarKind::Integer, 1, 3);
		case EExternSimpleType::Int4:			return MIR::FType::MakePrimitive(EScalarKind::Integer, 1, 4);
		case EExternSimpleType::Int3x3:			return MIR::FType::MakePrimitive(EScalarKind::Integer, 3, 3);
		case EExternSimpleType::Int4x4:			return MIR::FType::MakePrimitive(EScalarKind::Integer, 4, 4);
		case EExternSimpleType::Float1:			return MIR::FType::MakePrimitive(EScalarKind::Float, 1, 1);
		case EExternSimpleType::Float2:			return MIR::FType::MakePrimitive(EScalarKind::Float, 1, 2);
		case EExternSimpleType::Float3:			return MIR::FType::MakePrimitive(EScalarKind::Float, 1, 3);
		case EExternSimpleType::Float4:			return MIR::FType::MakePrimitive(EScalarKind::Float, 1, 4);
		case EExternSimpleType::Float3x3:		return MIR::FType::MakePrimitive(EScalarKind::Float, 3, 3);
		case EExternSimpleType::Float4x4:		return MIR::FType::MakePrimitive(EScalarKind::Float, 4, 4);
		case EExternSimpleType::Double1:		return MIR::FType::MakePrimitive(EScalarKind::Double, 1, 1);
		case EExternSimpleType::Double2:		return MIR::FType::MakePrimitive(EScalarKind::Double, 1, 2);
		case EExternSimpleType::Double3:		return MIR::FType::MakePrimitive(EScalarKind::Double, 1, 3);
		case EExternSimpleType::Double4:		return MIR::FType::MakePrimitive(EScalarKind::Double, 1, 4);
		case EExternSimpleType::Double3x3:		return MIR::FType::MakePrimitive(EScalarKind::Double, 3, 3);
		case EExternSimpleType::Double4x4:		return MIR::FType::MakePrimitive(EScalarKind::Double, 4, 4);
		default: UE_MIR_UNREACHABLE();
	}
}

MIR::FExternInfo FExternSimpleHLSL::GetInfo() const
{
	return
	{
		.Name = TEXT("ExternSimpleHLSL"),
		.Type = ToType(Type),
		.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		.EstimatedTextureSamples = EstimatedTextureSamples,
	};
}

void FExternSimpleHLSL::ToHLSL(MIR::FExternPrinterHLSL& Printer) const
{
	Printer << CodeHLSL;
}

void FExternSimpleHLSL::EmitDebugInfo(FString& Out) const
{
	Out.Appendf(TEXT("Code=\"%s\""), CodeHLSL);
}

void FExternSimpleHLSL::CopyTo(FExternSimpleHLSL& Other) const
{
	Other.CodeHLSL = CodeHLSL;
	Other.Type = Type;
	Other.EstimatedTextureSamples = EstimatedTextureSamples;
}

//------------------------------------------------------------------------
//                        FExternPrinterHLSL
//------------------------------------------------------------------------

FExternPrinterHLSL& FExternPrinterHLSL::operator<<(const TCHAR* String)
{
	const TCHAR* Ch = String;
	while (*Ch)
	{
		if (*Ch == TEXT('$'))
		{
			++Ch;
			int32 ArgIndex = 0;
			bool bHasDigits = false;
			while (FChar::IsDigit(*Ch))
			{
				bHasDigits = true;
				const int32 Digit = *Ch - TEXT('0');
				ArgIndex = ArgIndex * 10 + Digit;
				++Ch;
			}
			if (!bHasDigits)
			{
				UE_LOGF(LogMIR, Error, "Dangling $ argument found in HLSL template string of MIR extern instruction during translation. Parsed string: %ls", String);
				return *this;
			}
			if (!Arguments.IsValidIndex(ArgIndex))
			{
				UE_LOGF(LogMIR, Error, "Argument index %d out of bounds argument found in HLSL template string of MIR extern instruction during translation. Parsed string: %ls", ArgIndex, String);
				return *this;
			}
			*this << Arguments[ArgIndex];
			continue;
		}
		else if (*Ch == TEXT('<'))
		{
			if (FCString::Strncmp(Ch, TEXT("<PREV>"), 6) == 0)
			{
				if (bIsPreviousFrame)
				{
					Buffer.Append(TEXTVIEW("Prev"));
				}
				Ch += 6;
				continue;
			}
			else if (FCString::Strncmp(Ch, TEXT("<PREVFRAME>"), 11) == 0)
			{
				if (bIsPreviousFrame)
				{
					Buffer.Append(TEXTVIEW("PrevFrame"));
				}
				Ch += 11;
				continue;
			}
			else if (FCString::Strncmp(Ch, TEXT("<PREVIOUS>"), 10) == 0)
			{
				if (bIsPreviousFrame)
				{
					Buffer.Append(TEXTVIEW("Previous"));
				}
				Ch += 10;
				continue;
			}
		}
		Buffer.AppendChar(*Ch);
		++Ch;
	}
	return *this;
}

} // namespace MIR

#endif // WITH_EDITOR
