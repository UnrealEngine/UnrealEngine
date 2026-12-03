// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Inc/VerseLocalizationGen.h"
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Text/FilePathUtils.h"
#include "Compiler/Inc/Diagnostics/Diagnostics.h"
#include "Compiler/Inc/Semantics/SemanticFunction.h"
#include "Compiler/Inc/Semantics/SemanticProgram.h"
#include "Compiler/Inc/Syntax/VstNode.h"
#include "Compiler/Inc/Toolchain/CommandLine.h"

#include <cmath>
#include <cstdio>

namespace VerseInc::Private_VerseLocalizationGenImpl {
	namespace Private {
        struct FImpl : VerseInc::SAstVisitor
		{
			const VerseInc::CSemanticProgram& Program;
			VerseInc::CDiagnostics& Diagnostics;
            uLang::TArray<VerseInc::FSolLocalizationInfo>& LocalizationInfo;
            uLang::TArray<VerseInc::FSolLocalizationInfo>& StringInfo;
            const VerseInc::CAstPackage* Package = nullptr;

			explicit FImpl(const VerseInc::CSemanticProgram& Program,
                           VerseInc::CDiagnostics& Diagnostics,
                           uLang::TArray<VerseInc::FSolLocalizationInfo>& LocalizationInfo,
                           uLang::TArray<VerseInc::FSolLocalizationInfo>& StringInfo)
				: Program(Program)
				, Diagnostics(Diagnostics)
				, LocalizationInfo(LocalizationInfo)
                , StringInfo(StringInfo)
			{
			}

			void ScrapeProgram()
			{
				Visit(*Program._AstProject);
			}

			//-------------------------------------------------------------------------------------------------
			template<typename... ResultArgsType>
			void AppendGlitch(const VerseInc::CAstNode& AstNode, ResultArgsType&&... ResultArgs)
			{
				VerseInc::SGlitchResult Glitch(uLang::ForwardArg<ResultArgsType>(ResultArgs)...);
				if (AstNode.GetNodeType() == uLang::Cases<VerseInc::EAstNodeType::Context_Package, VerseInc::EAstNodeType::Definition_Module>
					&& (!AstNode.GetMappedVstNode().Get() || !AstNode.GetMappedVstNode().Get()->Whence().IsValid()))
				{
					Diagnostics.AppendGlitch(uLang::Move(Glitch), VerseInc::SGlitchLocus());
				}
				else
				{
					ULANG_ASSERTF(
						AstNode.GetMappedVstNode().Get() && AstNode.GetMappedVstNode().Get()->Whence().IsValid(),
						"Expected valid whence for node used as glitch locus on %s id:%i - %s",
						AstNode.GetErrorDesc().AsCString(),
						VerseInc::GetDiagnosticInfo(Glitch._Id).ReferenceCode,
						Glitch._Message.AsCString());
					Diagnostics.AppendGlitch(uLang::Move(Glitch), VerseInc::SGlitchLocus(&AstNode));
				}
			}

            //-------------------------------------------------------------------------------------------------
            void ScrapeString(const VerseInc::CExprString& StringAst)
            {
                VerseInc::SGlitchLocus GlitchLocus(&StringAst);
                StringInfo.Emplace(StringAst._String, GlitchLocus.AsFormattedString());
                StringInfo.Last().PackageName = Package ? Package->_Name : uLang::CUTF8String();
            }

			//-------------------------------------------------------------------------------------------------
			void ScrapeLocalization(const VerseInc::CExprDefinition& DefinitionAst)
			{
				uLang::TSPtr<VerseInc::CExpressionBase> Value = DefinitionAst.Value();
				if (!Value)
				{
                    /* We allowed this in an earlier version of the compiler in the case of a localization in an
                    * abstract class, and will allow it now until we have support for breaking changes for
                    * to-be-published projects, without breaking already published projects (SOL-5053).
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"Value is missing for localization.");
                    */
					return;
				}

				if (Value->GetNodeType() == VerseInc::EAstNodeType::External)
				{ // We are in a digest, and there is nothing to see here
					return;
				}
				if (Value->GetNodeType() != VerseInc::EAstNodeType::Invoke_Type)
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"Expected a type invocation here.");
					return;
				}

				Value = static_cast<VerseInc::CExprInvokeType&>(*Value)._Argument;

				if (Value->GetNodeType() != VerseInc::EAstNodeType::Invoke_Invocation)
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"Expected an invocation for localization.");
					return;
				}

				VerseInc::CExprInvocation& Invocation = static_cast<VerseInc::CExprInvocation&>(*Value);

				if (!Invocation.GetArgument())
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"No arguments for localization.");
					return;
				}

				if (Invocation.GetArgument()->GetNodeType() != VerseInc::EAstNodeType::Invoke_MakeTuple)
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"Expected a tuple for localization,");
					return;
				}

				VerseInc::CExprMakeTuple& MakeTuple = static_cast<VerseInc::CExprMakeTuple&>(*Invocation.GetArgument());

				if (MakeTuple.SubExprNum() < 2)
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"Too few arguments for localization");
					return;
				}

				if (!MakeTuple.GetSubExprs()[0])
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"No path for localization.");
					return;
				}

				if (MakeTuple.GetSubExprs()[0]->GetNodeType() != VerseInc::EAstNodeType::Literal_String)
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"Localization path must be a string at this point.");
					return;
				}
				const uLang::CUTF8String& Path = static_cast<VerseInc::CExprString&>(*MakeTuple.GetSubExprs()[0])._String;

				if (!MakeTuple.GetSubExprs()[0])
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"No default for localization.");
					return;
				}

				if (MakeTuple.GetSubExprs()[1]->GetNodeType() != VerseInc::EAstNodeType::Literal_String)
				{
					AppendGlitch(
						DefinitionAst,
						VerseInc::EDiagnostic::ErrSyntax_InternalError,
						"Localization default must be a string.");
					return;
				}
				const uLang::CUTF8String& Default = static_cast<VerseInc::CExprString&>(*MakeTuple.GetSubExprs()[1])._String;

				VerseInc::SGlitchLocus GlitchLocus(&DefinitionAst);
                LocalizationInfo.Emplace(Path, Default, GlitchLocus.AsFormattedString());
                LocalizationInfo.Last().PackageName = Package ? Package->_Name : uLang::CUTF8String();
			}

			// VerseInc::SAstVisitor interface 
			void Visit(VerseInc::CAstNode& Node)
			{
				const VerseInc::EAstNodeType NodeType = Node.GetNodeType();
				if (NodeType == VerseInc::EAstNodeType::Context_Package)
				{
					const VerseInc::CAstPackage* OuterPackage = Package;
					Package = &static_cast<const VerseInc::CAstPackage&>(Node);
					Node.VisitChildren(*this);
					Package = OuterPackage;
					return;
				}
				if (NodeType == VerseInc::EAstNodeType::Definition_Function)
				{
					VerseInc::CExprFunctionDefinition& Function = static_cast<VerseInc::CExprFunctionDefinition&>(Node);
					if (Function._Function->HasAttributeClass(Program._localizes, Program))
					{
						ScrapeLocalization(Function);
					}
				}
				else if (NodeType == VerseInc::EAstNodeType::Definition_Data)
				{
					VerseInc::CExprDataDefinition& DataDefAst = static_cast<VerseInc::CExprDataDefinition&>(Node);
					if (DataDefAst._DataMember->HasAttributeClass(Program._localizes, Program))
					{
						ScrapeLocalization(DataDefAst);
					}
				}
                else if (NodeType == VerseInc::EAstNodeType::Literal_String)
                {
                    ScrapeString(static_cast<VerseInc::CExprString&>(Node));
                }
				Node.VisitChildren(*this);
			}

			virtual void Visit(const char* FieldName, VerseInc::CAstNode& AstNode) override { Visit(AstNode); }
			virtual void VisitElement(VerseInc::CAstNode& AstNode) override { Visit(AstNode); }
		};

	}
}

namespace VerseInc
{
void FVerseLocalizationGen::operator()(const VerseInc::CSemanticProgram& Program,
    VerseInc::CDiagnostics& Diagnostics,
    uLang::TArray<VerseInc::FSolLocalizationInfo>& LocalizationInfo,
    uLang::TArray<VerseInc::FSolLocalizationInfo>& StringInfo) const
{
    Private_VerseLocalizationGenImpl::Private::FImpl Impl(Program, Diagnostics, LocalizationInfo, StringInfo);
    Impl.ScrapeProgram();
}
}

