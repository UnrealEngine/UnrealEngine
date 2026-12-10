// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/VerseLocalizationGen.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/FilePathUtils.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Semantics/SemanticFunction.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/Syntax/VstNode.h"
#include "Compiler/Legacy/Toolchain/CommandLine.h"

#include <cmath>
#include <cstdio>

namespace {
	namespace Private {
        struct FImpl : VerseLegacy::SAstVisitor
		{
			const VerseLegacy::CSemanticProgram& Program;
			VerseLegacy::CDiagnostics& Diagnostics;
            uLang::TArray<VerseLegacy::FSolLocalizationInfo>& LocalizationInfo;
            uLang::TArray<VerseLegacy::FSolLocalizationInfo>& StringInfo;
            const VerseLegacy::CAstPackage* Package = nullptr;

			explicit FImpl(const VerseLegacy::CSemanticProgram& Program,
                           VerseLegacy::CDiagnostics& Diagnostics,
                           uLang::TArray<VerseLegacy::FSolLocalizationInfo>& LocalizationInfo,
                           uLang::TArray<VerseLegacy::FSolLocalizationInfo>& StringInfo)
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
			void AppendGlitch(const VerseLegacy::CAstNode& AstNode, ResultArgsType&&... ResultArgs)
			{
				VerseLegacy::SGlitchResult Glitch(uLang::ForwardArg<ResultArgsType>(ResultArgs)...);
				if (AstNode.GetNodeType() == uLang::Cases<VerseLegacy::EAstNodeType::Context_Package, VerseLegacy::EAstNodeType::Definition_Module>
					&& (!AstNode.GetMappedVstNode() || !AstNode.GetMappedVstNode()->Whence().IsValid()))
				{
					Diagnostics.AppendGlitch(uLang::Move(Glitch), VerseLegacy::SGlitchLocus());
				}
				else
				{
					ULANG_ASSERTF(
						AstNode.GetMappedVstNode() && AstNode.GetMappedVstNode()->Whence().IsValid(),
						"Expected valid whence for node used as glitch locus on %s id:%i - %s",
						AstNode.GetErrorDesc().AsCString(),
						VerseLegacy::GetDiagnosticInfo(Glitch._Id).ReferenceCode,
						Glitch._Message.AsCString());
					Diagnostics.AppendGlitch(uLang::Move(Glitch), VerseLegacy::SGlitchLocus(&AstNode));
				}
			}

            //-------------------------------------------------------------------------------------------------
            void ScrapeString(const VerseLegacy::CExprString& StringAst)
            {
                VerseLegacy::SGlitchLocus GlitchLocus(&StringAst);
                StringInfo.Emplace(StringAst._String, GlitchLocus.AsFormattedString());
                StringInfo.Last().PackageName = Package ? Package->_Name : uLang::CUTF8String();
            }

			//-------------------------------------------------------------------------------------------------
			void ScrapeLocalization(const VerseLegacy::CExprDefinition& DefinitionAst)
			{
				uLang::TSPtr<VerseLegacy::CExpressionBase> Value = DefinitionAst.Value();
				if (!Value)
				{
                    /* We allowed this in an earlier version of the compiler in the case of a localization in an
                    * abstract class, and will allow it now until we have support for breaking changes for
                    * to-be-published projects, without breaking already published projects (SOL-5053).
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"Value is missing for localization.");
                    */
					return;
				}

				if (Value->GetNodeType() == VerseLegacy::EAstNodeType::External)
				{ // We are in a digest, and there is nothing to see here
					return;
				}
				if (Value->GetNodeType() != VerseLegacy::EAstNodeType::Invoke_Type)
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"Expected a type invocation here.");
					return;
				}

				Value = static_cast<VerseLegacy::CExprInvokeType&>(*Value)._Argument;

				if (Value->GetNodeType() != VerseLegacy::EAstNodeType::Invoke_Invocation)
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"Expected an invocation for localization.");
					return;
				}

				VerseLegacy::CExprInvocation& Invocation = static_cast<VerseLegacy::CExprInvocation&>(*Value);

				if (!Invocation.GetArgument())
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"No arguments for localization.");
					return;
				}

				if (Invocation.GetArgument()->GetNodeType() != VerseLegacy::EAstNodeType::Invoke_MakeTuple)
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"Expected a tuple for localization,");
					return;
				}

				VerseLegacy::CExprMakeTuple& MakeTuple = static_cast<VerseLegacy::CExprMakeTuple&>(*Invocation.GetArgument());

				if (MakeTuple.SubExprNum() < 2)
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"Too few arguments for localization");
					return;
				}

				if (!MakeTuple.GetSubExprs()[0])
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"No path for localization.");
					return;
				}

				if (MakeTuple.GetSubExprs()[0]->GetNodeType() != VerseLegacy::EAstNodeType::Literal_String)
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"Localization path must be a string at this point.");
					return;
				}
				const uLang::CUTF8String& Path = static_cast<VerseLegacy::CExprString&>(*MakeTuple.GetSubExprs()[0])._String;

				if (!MakeTuple.GetSubExprs()[0])
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"No default for localization.");
					return;
				}

				if (MakeTuple.GetSubExprs()[1]->GetNodeType() != VerseLegacy::EAstNodeType::Literal_String)
				{
					AppendGlitch(
						DefinitionAst,
						VerseLegacy::EDiagnostic::ErrSyntax_InternalError,
						"Localization default must be a string.");
					return;
				}
				const uLang::CUTF8String& Default = static_cast<VerseLegacy::CExprString&>(*MakeTuple.GetSubExprs()[1])._String;

				VerseLegacy::SGlitchLocus GlitchLocus(&DefinitionAst);
                LocalizationInfo.Emplace(Path, Default, GlitchLocus.AsFormattedString());
                LocalizationInfo.Last().PackageName = Package ? Package->_Name : uLang::CUTF8String();
			}

			// VerseLegacy::SAstVisitor interface 
			void Visit(VerseLegacy::CAstNode& Node)
			{
				const VerseLegacy::EAstNodeType NodeType = Node.GetNodeType();
				if (NodeType == VerseLegacy::EAstNodeType::Context_Package)
				{
					const VerseLegacy::CAstPackage* OuterPackage = Package;
					Package = &static_cast<const VerseLegacy::CAstPackage&>(Node);
					Node.VisitChildren(*this);
					Package = OuterPackage;
					return;
				}
				if (NodeType == VerseLegacy::EAstNodeType::Definition_Function)
				{
					VerseLegacy::CExprFunctionDefinition& Function = static_cast<VerseLegacy::CExprFunctionDefinition&>(Node);
					if (Function._Function->HasAttributeClass(Program._localizes, Program))
					{
						ScrapeLocalization(Function);
					}
				}
				else if (NodeType == VerseLegacy::EAstNodeType::Definition_Data)
				{
					VerseLegacy::CExprDataDefinition& DataDefAst = static_cast<VerseLegacy::CExprDataDefinition&>(Node);
					if (DataDefAst._DataMember->HasAttributeClass(Program._localizes, Program))
					{
						ScrapeLocalization(DataDefAst);
					}
				}
                else if (NodeType == VerseLegacy::EAstNodeType::Literal_String)
                {
                    ScrapeString(static_cast<VerseLegacy::CExprString&>(Node));
                }
				Node.VisitChildren(*this);
			}

			virtual void Visit(const char* FieldName, VerseLegacy::CAstNode& AstNode) override { Visit(AstNode); }
			virtual void VisitElement(VerseLegacy::CAstNode& AstNode) override { Visit(AstNode); }
		};

	}
}

namespace VerseLegacy
{
void FVerseLocalizationGen::operator()(const VerseLegacy::CSemanticProgram& Program,
    VerseLegacy::CDiagnostics& Diagnostics,
    uLang::TArray<VerseLegacy::FSolLocalizationInfo>& LocalizationInfo,
    uLang::TArray<VerseLegacy::FSolLocalizationInfo>& StringInfo) const
{
    ::Private::FImpl Impl(Program, Diagnostics, LocalizationInfo, StringInfo);
    Impl.ScrapeProgram();
}
}

