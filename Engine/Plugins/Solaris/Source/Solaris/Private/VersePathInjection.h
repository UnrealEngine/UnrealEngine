// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Misc/VersePath.h"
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

	UE::Core::FStrongVersePath ProcessModule(const uLang::CModule* Module);
	UE::Core::FStrongVersePath ProcessClass(const uLang::CClass* Class);
	UE::Core::FStrongVersePath ProcessFunction(const uLang::CFunction* Function);
	UE::Core::FStrongVersePath ProcessData(const uLang::CDataDefinition* DataDefinition);
	UE::Core::FStrongVersePath ProcessTypeAlias(const uLang::CTypeAlias* TypeAlias);
	
	UE::Core::FStrongVersePath GetEnclosingScopePath(const uLang::CScope* Scope);
	UE::Core::FStrongVersePath GetEnclosingDefinitionPath(const uLang::CDefinition* Definition);

	void SetAccessLevel(const uLang::SAccessLevel& AccessLevel, EVerseAccessLevel& OutAccess, ::TArray<UE::Core::FStrongVersePath>& OutScopeAccessPaths);
	void SetPackage(const uLang::CAstPackage* Package);

private:
	const uLang::CAstPackage* VisitedPackage;
	TSet<const uLang::CAstNode*> VisitedNodes;
	/** Modules whose path is being registered, as resolving a module's scoped access can lead back to the module itself */
	TSet<const uLang::CModule*> ModulesBeingProcessed;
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
	TMap<FName, TSet<TPair<FString, FString>>> PackageNameToClassPathPairs;
	TSet<UE::VersePathRegistry::FRegistryBuilder> PackageRegistryBuilders;
};