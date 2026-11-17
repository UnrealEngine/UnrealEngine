// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Materials/MIR/MIRExtern.h"
#include "Materials/MIR/MIRInternal.h"
#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionUtils.h"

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

void FExternAnalysisContext::Error(FString Message)
{
	const FMetadataBuilder::FValueSource Source = MetadataBuilder->FindValueSource(Extern_Internal);
	Internal::ReportError(Module, Source.Expression, Source.Subgraph, MoveTemp(Message));
}

//------------------------------------------------------------------------
//                          FExternFromInlineDecl
//------------------------------------------------------------------------

MIR::FExternInfo FExternFromInlineDecl::GetInfo() const
{
	check((Decl->CodeHLSLDDX && Decl->CodeHLSLDDY) || (!Decl->CodeHLSLDDX && !Decl->CodeHLSLDDY)); // Either both derivative snippets should be provided or neither
	
	// If no derivative was provided and this extern does not explicitly disallow derivatives, add the ZeroDerivatives flag
	EExternFlags Flags = Decl->Flags;
	if (!Decl->CodeHLSLDDX && (Flags & MIR::EExternFlags::NoDifferentials) == MIR::EExternFlags::None)
	{
		Flags |= MIR::EExternFlags::ZeroDifferentials;
	}

	return
		{
			.Name 			  = TEXT("ExternFromInlineDecl"),
			.Type 			  = Decl->Type,
			.DifferentialType = Decl->DifferentialType,
			.Flags 			  = Flags,
			.EstimatedTextureSamples = Decl->EstimatedTextureSamples,
		};
}

void FExternFromInlineDecl::Analyze(FExternAnalysisContext& Context)
{
	// Validate this external code can be used for the current material domain. Empty list implies no  restriction on material domains.
	const EMaterialDomain Domain = Context.Module->GetMaterialDomain();
	if ((Decl->MaterialDomainMask & (1 << (uint32)Domain)) == 0)
	{
		Context.Errorf(TEXT("Inline HLSL instruction does not support material domain '%s'."), *MaterialDomainString(Domain));
	}

	// Cast from material feature level enum to RHI feature level enum
	if (Context.Module->GetFeatureLevel() < (ERHIFeatureLevel::Type)Decl->MinimumFeatureLevel)
	{
		FString FeatureLevelName;
		FString MinimumFeatureLevelName;
		GetFeatureLevelName(Context.Module->GetFeatureLevel(), FeatureLevelName);
		GetFeatureLevelName((ERHIFeatureLevel::Type)Decl->MinimumFeatureLevel, MinimumFeatureLevelName);

		Context.Errorf(TEXT("Inline HLSL instruction requires feature level %s. Current feature level is %s."), *MinimumFeatureLevelName, *FeatureLevelName);
	}

	// Merge declared graph properties into every entry point: they are intrinsic to this inline HLSL instruction.
	Context.AddGraphProperties(Decl->GraphProperties);

	// Precision overrides
	if (Context.Extern_Internal)
	{
		Context.Extern_Internal->PrecisionFlags |= Decl->PrecisionFlags;
	}
}

void FExternFromInlineDecl::AnalyzeInStage(FExternAnalysisContext& Context, EStage Stage)
{
	if (!IsStageInMask(Stage, Decl->AllowedStages))
	{
		Context.Errorf(TEXT("Inline HLSL instruction not valid in the %s stage."), LexToString(Stage));
	}
}

void FExternFromInlineDecl::ToHLSL(FExternPrinterHLSL& Printer) const
{
	switch (Printer.Differential)
	{
		case EExternDifferential::None:        Printer << Decl->CodeHLSL; break;
		case EExternDifferential::ScreenSpaceX: check(Decl->CodeHLSLDDX); Printer << Decl->CodeHLSLDDX; break;
		case EExternDifferential::ScreenSpaceY: check(Decl->CodeHLSLDDY); Printer << Decl->CodeHLSLDDY; break;
	}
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
		case EExternSimpleType::SubstrateData:	return MIR::FType::MakeSubstrateData();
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
				UE_LOGF(LogMaterial, Error, "Dangling $ argument found in HLSL template string of MIR extern instruction during translation. Parsed string: %ls", String);
				return *this;
			}
			if (!Arguments.IsValidIndex(ArgIndex))
			{
				UE_LOGF(LogMaterial, Error, "Argument index %d out of bounds argument found in HLSL template string of MIR extern instruction during translation. Parsed string: %ls", ArgIndex, String);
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
