// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Verse/VersePathRegistry.h"
#include "uLang/CompilerPasses/ApiLayerInjections.h"

struct AUTORTFM_DISABLE FVersePathVisitor : public uLang::SAstVisitor
{
	virtual ~FVersePathVisitor() = default;
	explicit FVersePathVisitor(const uLang::TSRef<uLang::CSemanticProgram>& InSemanticProgram, TSet<TPair<FString, FString>>& InImportedClassPaths, UE::VersePathRegistry::FRegistryBuilder& InRegistryBuilder);

	//~ Begin SAstVisitor interface
	virtual void Visit(const char* FieldName, uLang::CAstNode& AstNode) override
	{
		VisitElement(AstNode);
	}
	virtual void VisitElement(uLang::CAstNode& AstNode) override;
	//~ End SAstVisitor interface

	FString ProcessModule(const uLang::CModule* Module);
	FString ProcessClass(const uLang::CClass* Class);
	FString ProcessFunction(const uLang::CFunction* Function);
	FString ProcessData(const uLang::CDataDefinition* DataDefinition);
	FString ProcessTypeAlias(const uLang::CTypeAlias* TypeAlias);
	
	FString GetEnclosingScopePath(const uLang::CScope* Scope);
	FString GetEnclosingDefinitionPath(const uLang::CDefinition* Definition);

	void SetAccessLevel(const uLang::SAccessLevel& AccessLevel, EVerseAccessLevel& OutAccess, ::TArray<FString>& OutScopeAccessPaths);
	void SetPackage(const uLang::CAstPackage* Package);

private:
	const uLang::CAstPackage* VisitedPackage;
	TSet<const uLang::CAstNode*> VisitedNodes;
	const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram;
	TSet<TPair<FString, FString>>& ClassToImportedClassPath;
	UE::VersePathRegistry::FRegistryBuilder& RegistryBuilder;
};

class AUTORTFM_DISABLE FVersePathInjection : public uLang::IPostSemAnalysisInjection
{
public:
	//~ Begin IPostSemAnalysisInjection interface
	virtual bool Ingest(const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram, const uLang::SProgramContext& ProgramContext, const uLang::SBuildContext& BuildContext) override;
	//~ End IPostSemAnalysisInjection interface

	// Empties any containers populated during compilation
	void Empty();

	// Generates path registry builder from any imported classes found during compilation.
	bool PopulatePrefabRegistry(UE::VersePathRegistry::FRegistryBuilder& OutPrefabRegistryBuilder);

	// Map of Package names to set of {Verse Class Scope Path, UE5 Imported Class Path} pairs
	TMap<FString, TSet<TPair<FString, FString>>> PackageNameToClassPathPairs;
	TArray<UE::VersePathRegistry::FRegistryBuilder> OrderedPackageRegistries;
};